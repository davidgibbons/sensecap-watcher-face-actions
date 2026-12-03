# Watcher Face Actions

Firmware for the [SenseCAP Watcher](https://www.seeedstudio.com/watcher) that recognises people by face and lets each person start a Home Assistant workflow, either at a tap or as soon as they're recognised.

Recognition runs entirely on the Watcher. Camera frames and face fingerprints never leave the device; Home Assistant receives only a name and an action ID. There is no voice and no cloud service.

## How it works

1. The Himax chip detects a face and computes a 128-number **fingerprint**: a summary of the face that matches the same person across photos.
2. The ESP32 compares it with the fingerprints it has stored. After about 5 seconds of agreeing frames it shows that person's picture and name.
3. The top half of the screen shows up to three buttons for that person's actions; the bottom half is Cancel. Cancelling can be undone with a tap within 3 seconds.
4. Each tap, and each recognition, is sent to Home Assistant over MQTT, where your automations act on it.

## Requirements

- A SenseCAP Watcher and a USB-C data cable.
- A Mac on Apple silicon. `himax/build.sh` uses the macOS toolchain and image tool.
- [ESP-IDF](https://docs.espressif.com/projects/esp-idf/en/v5.5.4/esp32s3/get-started/) 5.5.
- GNU Make and uv: `brew install make uv`.
- For Home Assistant: the MQTT integration and a broker such as Mosquitto.

## Set up

1. Fetch the Watcher's board support files:

   ```sh
   git clone https://github.com/Seeed-Studio/SenseCAP-Watcher-Firmware third_party/SenseCAP-Watcher-Firmware
   git -C third_party/SenseCAP-Watcher-Firmware checkout 8e37f7c
   git -C third_party/SenseCAP-Watcher-Firmware submodule update --init components/rlottie/rlottie
   ```

2. Copy `esp32/sdkconfig.secrets.example` to `esp32/sdkconfig.secrets` and fill it in: Wi-Fi, an API token (`openssl rand -hex 16`), the names of the people who will use it, and your MQTT broker. git ignores this file.

3. Plug in the Watcher. It shows up as two serial ports, `/dev/cu.usbmodem*`, one for each chip. Build and flash the Himax firmware and the face models:

   ```sh
   himax/build.sh --flash /dev/cu.usbmodemXXXX
   ```

   The first run downloads the Arm toolchain, the Himax SDK and the models. If flashing doesn't start, you have the ESP32's port; try the other one.

4. Build and flash the ESP32 firmware over the other port, in a shell where ESP-IDF's `export.sh` has been sourced:

   ```sh
   cd esp32
   idf.py build
   idf.py -p /dev/cu.usbmodemYYYY flash
   ```

After this, update the ESP32 over Wi-Fi:

```sh
(cd esp32 && idf.py build) && scripts/ota.py
```

A build that never connects to Wi-Fi is rolled back on the next restart. The Himax firmware can only be updated over USB.

## Enrol people

At the Watcher: swipe up, tap your name, and look at the camera until the screen says **Saved**. Enrol again in different light to add another fingerprint; the Watcher keeps up to 32 across everyone.

From Immich: `scripts/immich_enroll.py` builds fingerprints from the faces Immich has already tagged and copies each person's profile picture to the Watcher. Usage is in the script's docstring. Phone photos match less closely than on-device enrolment, so use it alongside enrolment, not instead.

Names are limited to 15 bytes.

## Home Assistant

The Watcher announces itself through MQTT discovery as an event entity named after its hostname, `event.face_watcher` by default. Each event carries:

| `event_type` | When | Attributes |
|---|---|---|
| `confirmed` | Someone was recognised | `person` |
| `action` | An action ran, by tap or automatically | `person`, `action` |

### Give people actions

Publish the action list, retained, to `face_watcher/<hostname>/actions`:

```yaml
action: mqtt.publish
data:
  topic: face_watcher/face-watcher/actions
  retain: true
  payload: >-
    {"actions": [
      {"id": "laundry", "label": "Start laundry", "people": ["Alice", "Bob"]},
      {"id": "arrived", "mode": "auto"}
    ]}
```

- `id` is required and is what your automations match on.
- `label` is the button text; it defaults to `id`.
- `mode` is `confirm` (a button; the default) or `auto` (runs as soon as the person is recognised).
- `people` limits an action to those names; leave it out for everyone.

A person sees at most 3 buttons and runs at most 8 automatic actions. The whole list must fit in about 1 KB. If the list is invalid, the Watcher logs it and keeps the previous one.

### Act on a tap

```yaml
triggers:
  - trigger: state
    entity_id: event.face_watcher
conditions:
  - condition: state
    entity_id: event.face_watcher
    attribute: event_type
    state: action
  - condition: state
    entity_id: event.face_watcher
    attribute: action
    state: laundry
actions:
  - action: notify.notify
    data:
      message: "{{ trigger.to_state.attributes.person }} started the laundry"
```

### Show text on the idle screen

Publish plain text, retained, to `face_watcher/<hostname>/display`. The Watcher shows it while idle:

```yaml
action: mqtt.publish
data:
  topic: face_watcher/face-watcher/display
  retain: true
  payload: "Washer: Alice\n62%, 14 min left"
```

About four lines of 20 characters fit; text is cut off at 127 bytes. Publish an empty payload to clear it.

While text is showing, the Watcher ignores faces so people can read it. Tapping the screen lets it recognise someone for the next 20 seconds. Automatic actions don't run until then.

## Scripts

Run from the repository root. They read the Watcher's address and API token from `esp32/sdkconfig.secrets`. Any setting can be overridden with an environment variable, such as `WFA_HOST=192.168.1.50`. Each script's docstring has the full usage.

| Script | Does |
|---|---|
| `scripts/ota.py` | Installs the last ESP32 build over Wi-Fi |
| `scripts/backup.py` | Saves fingerprints and pictures to `backup/people.json`, or restores them with `--restore` |
| `scripts/immich_enroll.py` | Enrols people from Immich |
| `scripts/avatar.py` | Uses a photo file as someone's picture |
| `scripts/tune.py` | Streams detections and match scores, for tuning |

The fingerprints in a backup are biometric data. `backup.py` writes the file readable only by you, and git ignores `backup/`.

The HTTP API the scripts use is listed in `esp32/main/api.h`.

## Tests

```sh
cd esp32
cc -Wall -Imain test/test_confirm.c -o /tmp/test_confirm && /tmp/test_confirm
I=$IDF_PATH/components/json/cJSON
cc -Wall -Imain -I$I test/test_actions.c main/actions.c $I/cJSON.c -o /tmp/test_actions && /tmp/test_actions
```

## License

Apache-2.0; see [LICENSE](LICENSE) and [NOTICE](NOTICE).

The face models flashed by `himax/build.sh` are not part of this project. They derive from InsightFace and are licensed for **non-commercial research use only**; see the [model license](https://github.com/Seeed-Solution/grove-vision-face-embedding/blob/main/MODEL_LICENSE.md).
