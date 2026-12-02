"""Settings and HTTP calls shared by the scripts.

Settings come from esp32/sdkconfig.secrets (CONFIG_WFA_<NAME>); an environment variable
WFA_<NAME> overrides one. The Watcher is found at WFA_HOST, else <hostname>.local.
"""
import os, re, urllib.request
from pathlib import Path

SECRETS = Path(__file__).resolve().parent.parent / "esp32" / "sdkconfig.secrets"
NAME_BYTES = 15  # longest name the Watcher keeps (NAME_LEN - 1 in esp32/main/people.h)


def setting(name, default=""):
    if f"WFA_{name}" in os.environ:
        return os.environ[f"WFA_{name}"]
    m = SECRETS.exists() and re.search(rf'^CONFIG_WFA_{name}="(.*)"', SECRETS.read_text(), re.M)
    return m.group(1) if m else default


def people():
    """The configured names, WFA_PEOPLE="Alice,Bob"."""
    return [n.strip() for n in setting("PEOPLE").split(",") if n.strip()]


def short(name):
    return name.encode()[:NAME_BYTES].decode(errors="ignore")


def call(path, body=None, timeout=10):
    """GET, or POST when body (str or bytes) is given. Returns the reply as bytes."""
    host = setting("HOST") or setting("HOSTNAME", "face-watcher") + ".local"
    data = body.encode() if isinstance(body, str) else body
    req = urllib.request.Request(f"http://{host}{path}", data=data,
                                 headers={"Authorization": f"Bearer {setting('API_TOKEN')}"})
    with urllib.request.urlopen(req, timeout=timeout) as r:
        return r.read()
