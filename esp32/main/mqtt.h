// Home Assistant link over MQTT. With CONFIG_WFA_MQTT_URI set it:
//  - announces an event entity through MQTT discovery, with availability;
//  - publishes {"event_type": "confirmed"|"action", "person": ..., "action": ...} to
//    face_watcher/<hostname>/event;
//  - takes the action list (actions.h) from the retained face_watcher/<hostname>/actions;
//  - shows the plain text of the retained face_watcher/<hostname>/display on the idle screen.
#pragma once

void mqtt_start(void);
// Any task; never blocks. action may be NULL.
void mqtt_event(const char *type, const char *person, const char *action);
