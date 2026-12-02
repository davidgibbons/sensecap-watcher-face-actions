// LAN HTTP API for setup and tuning. Every request needs
// "Authorization: Bearer <CONFIG_WFA_API_TOKEN>"; the API stays off if the token is shorter
// than 16 characters.
//
//   GET  /faces?after=N  events newer than sequence N (JSON array)
//   GET  /people         enrolled fingerprints: [{"name", "tag"}]
//   GET  /backup         the same with each fingerprint as "emb", in the form POST /person takes
//   POST /enroll?name=X  train another fingerprint for X from the camera
//   POST /person?name=X[&tag=T]  save a fingerprint computed elsewhere (body: base64 of 128
//                        int8), replacing X's fingerprint tagged T if there is one; refused
//                        if it is too close to someone else
//   POST /forget?name=X  delete all of X's fingerprints and their picture
//   GET  /avatar?name=X  X's picture, as POST takes it
//   POST /avatar?name=X  picture shown while confirming X (body: 120x120 RGB565, big-endian)
//   POST /at             body is one AT command for the Himax chip, e.g. AT+SENSOR=1,1,2
//   POST /ota            body is build/watcher_face_actions.bin; installs it and restarts
#pragma once

void api_start(void);
