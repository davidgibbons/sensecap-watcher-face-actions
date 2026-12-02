cmake_minimum_required(VERSION 3.16)

# Wi-Fi credentials and the API token live in sdkconfig.secrets, which git ignores.
set(SDKCONFIG_DEFAULTS "sdkconfig.defaults;sdkconfig.secrets")
# ESP-IDF applies those only to settings sdkconfig lacks, so an edit after the first build
# would be ignored. Regenerate sdkconfig when either is newer, and re-run CMake on an edit.
foreach(f sdkconfig.defaults sdkconfig.secrets)
    if(EXISTS ${CMAKE_SOURCE_DIR}/${f} AND ${CMAKE_SOURCE_DIR}/${f} IS_NEWER_THAN ${CMAKE_SOURCE_DIR}/sdkconfig)
        file(REMOVE ${CMAKE_SOURCE_DIR}/sdkconfig)
    endif()
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/${f})
endforeach()

# The SDK's pinned rlottie declares cmake_minimum_required < 3.5, which CMake 4 rejects.
set(CMAKE_POLICY_VERSION_MINIMUM 3.5)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(watcher_face_actions)
