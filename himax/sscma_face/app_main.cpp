// SSCMA AT server for the Watcher's Himax chip, cut down to the commands the
// ESP32 needs plus AT+FACE, which streams face embeddings instead of images.

#include <atomic>
#include <string>

#include "face_pipeline.h"
#include "hx_drv_watchdog.h"
#include "sscma.h"
#include "sscma/main_task.hpp"

using namespace sscma;
using namespace sscma::main_task;

namespace {

int face_ready = 1;  // > 0: not tried yet; 0: ok; < 0: face_init error

std::string face_json(const face_result_t& r) {
    std::string s = concat_strings("{\"box\": [",
                                   std::to_string(r.x), ", ",
                                   std::to_string(r.y), ", ",
                                   std::to_string(r.w), ", ",
                                   std::to_string(r.h), ", ",
                                   std::to_string(r.score), "], \"pose\": [",
                                   std::to_string(r.yaw), ", ",
                                   std::to_string(r.pitch), ", ",
                                   std::to_string(r.roll), "]");
    if (r.has_emb) {
        char b64[((FACE_EMB_DIM + 2) / 3) * 4 + 1]{};
        el_base64_encode(reinterpret_cast<const unsigned char*>(r.emb), FACE_EMB_DIM, b64);
        s += concat_strings(", \"emb\": \"", b64, "\"");
    }
    return s + "}";
}

void reply(void* caller, const std::string& s) { static_cast<Transport*>(caller)->send_bytes(s.c_str(), s.size()); }

// One frame per executor task, re-queued until n_times is reached or BREAK
// bumps current_task_id, so AT+BREAK can interrupt it like AT+INVOKE.
void face_loop(std::string cmd, int32_t n_times, int32_t done, size_t task_id, void* caller) {
    if (n_times >= 0 && done >= n_times) return;
    if (static_resource->current_task_id.load() != task_id) return;

    auto          camera = static_resource->device->get_camera();
    el_img_t      frame{};
    face_result_t r{};
    el_err_code_t ret = camera->start_stream();
    if (ret == EL_OK) ret = camera->get_frame(&frame);
    if (ret == EL_OK && face_run(&frame, &r) != 0) ret = EL_ELOG;
    camera->stop_stream();

    // Only frames with a face, or errors, are worth the ESP32's attention.
    if (ret != EL_OK || r.found) {
        reply(caller,
              concat_strings("\r{\"type\": 1, \"name\": \"", cmd, "\", \"code\": ", std::to_string(ret),
                             ", \"data\": {\"count\": ", std::to_string(done), ", \"resolution\": [",
                             std::to_string(frame.rotate & 1 ? frame.height : frame.width), ", ",
                             std::to_string(frame.rotate & 1 ? frame.width : frame.height), "], \"faces\": [",
                             r.found ? face_json(r) : std::string(), "]}}\n"));
    }
    if (ret != EL_OK) return;

    static_resource->executor->add_task(
      [cmd = std::move(cmd), n_times, done, task_id, caller](const std::atomic<bool>& stop) {
          if (!stop.load()) face_loop(std::move(cmd), n_times, done + 1, task_id, caller);
      });
}

void start_face(const std::string& cmd, int32_t n_times, void* caller) {
    if (face_ready > 0) {
        // Shares the arena SSCMA would give its own engine; nothing else here loads a model.
        void* arena = el_aligned_malloc_once(32, CONFIG_SSCMA_TENSOR_ARENA_SIZE);
        // Seeed saw the embedding model's first AllocateTensors block for over 6 s
        // and trip the watchdog; give it room, then restore the normal timeout.
        hx_drv_watchdog_update(WATCHDOG_ID_0, 30000);
        face_ready = arena ? face_init(arena, CONFIG_SSCMA_TENSOR_ARENA_SIZE) : -100;
        hx_drv_watchdog_update(WATCHDOG_ID_0, WATCH_DOG_TIMEOUT_TH);
    }
    auto  sensor = static_resource->device->get_sensor_info(static_resource->current_sensor_id);
    int   code   = face_ready != 0 ? EL_EINVAL : (sensor.state == EL_SENSOR_STA_AVAIL ? EL_OK : EL_EIO);
    reply(caller,
          concat_strings("\r{\"type\": 0, \"name\": \"", cmd, "\", \"code\": ", std::to_string(code),
                         ", \"data\": {\"init\": ", std::to_string(face_ready), "}}\n"));
    if (code == EL_OK) face_loop(cmd, n_times, 0, static_resource->current_task_id.load(), caller);
}

template <typename F> void add(const char* name, const char* desc, const char* args, F&& on_task) {
    static_resource->instance->register_cmd(name, desc, args, [on_task](std::vector<std::string> argv, void* caller) {
        static_resource->executor->add_task(
          [on_task, argv = std::move(argv), caller](const std::atomic<bool>&) { on_task(argv, caller); });
        return EL_OK;
    });
}

void register_face_commands() {
    using argv_t = const std::vector<std::string>&;
    add("HELP?", "List available commands", "", [](argv_t, void* c) {
        print_help(static_resource->instance->get_registered_cmds(), c);
    });
    add("ID?", "Get device ID", "", [](argv_t a, void* c) { get_device_id(a[0], c); });
    add("NAME?", "Get device name", "", [](argv_t a, void* c) { get_device_name(a[0], c); });
    add("STAT?", "Get device status", "", [](argv_t a, void* c) { get_device_status(a[0], c); });
    add("VER?", "Get version details", "", [](argv_t a, void* c) { get_version(a[0], c); });
    add("MODEL?", "Get current model info", "", [](argv_t a, void* c) { get_model_info(a[0], c); });
    add("INFO", "Store info string to device flash", "\"INFO_STRING\"", [](argv_t a, void* c) { set_info(a, c); });
    add("INFO?", "Get info string from device flash", "", [](argv_t a, void* c) { get_info(a[0], c); });
    add("SENSORS?", "Get available sensors", "", [](argv_t a, void* c) { get_available_sensors(a[0], c); });
    add("SENSOR?", "Get current sensor info", "", [](argv_t a, void* c) { get_sensor_info(a[0], c); });
    add("SENSOR", "Set a default sensor by sensor ID", "SENSOR_ID,ENABLE/DISABLE,OPT_ID", [](argv_t a, void* c) {
        static_resource->current_task_id.fetch_add(1);
        set_sensor(a[0], std::atoi(a[1].c_str()), std::atoi(a[2].c_str()) != 0, std::atoi(a[3].c_str()), c);
    });
    add("FACE", "Stream face embeddings N times (-1 for forever)", "N_TIMES", [](argv_t a, void* c) {
        static_resource->current_task_id.fetch_add(1);
        start_face(a[0], std::atoi(a[1].c_str()), c);
    });
    add("LED", "Set LED status", "ENABLE/DISABLE", [](argv_t a, void*) { el_status_led(std::atoi(a[1].c_str())); });
    add("RST", "Reboot device", "", [](argv_t, void*) { static_resource->device->reset(); });
    add("OTA", "Enter OTA mode", "", [](argv_t, void*) { static_resource->device->enter_bootloader(); });

    // BREAK must stop the running task before it is queued, so it skips add().
    static_resource->instance->register_cmd(
      "BREAK", "Stop all running tasks", "", [](std::vector<std::string> argv, void* caller) {
          if (static_resource->is_ready.load()) static_resource->executor->try_stop_task();
          static_resource->executor->add_task([cmd = std::move(argv[0]), caller](const std::atomic<bool>&) {
              static_resource->current_task_id.fetch_add(1);
              break_task(cmd, caller);
          });
          return EL_OK;
      });
}

void app(void*) {
    init_static_resource();
    register_face_commands();
    xTaskCreate(wait_for_inputs, "listener", 4096, nullptr, 3, nullptr);
    vTaskDelete(nullptr);
}

}  // namespace

extern "C" int app_main(void) {
    puts("sscma_face build: " __DATE__ " " __TIME__);
    if (xTaskCreate(app, "app", 20480, NULL, 3, NULL) != pdPASS) {
        puts("APP creation failed!");
        while (1) {
        }
    }
    vTaskStartScheduler();
    return 0;
}
