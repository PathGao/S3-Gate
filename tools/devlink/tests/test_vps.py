"""VPS 的 mosquitto 配置在本机验证：同一份 conf 模板和 ACL、gen-certs.sh 签的证书，换个端口用 brew 的 mosquitto 起。
验证 TLS + CA 校验、拒绝匿名和错密码、按账号的 ACL。setup.sh 本身要 Debian + systemd，这里只做语法检查。"""

from __future__ import annotations

import shutil
import subprocess
import threading
import time

import paho.mqtt.client as mqtt
import pytest
from paho.mqtt.enums import CallbackAPIVersion

from conftest import DEVLINK_DIR, MOSQUITTO, free_port, kill, wait_port

VPS = DEVLINK_DIR / "vps"
PASSWD = shutil.which("mosquitto_passwd") or "/opt/homebrew/bin/mosquitto_passwd"


@pytest.fixture(scope="module")
def tls_broker(tmp_path_factory):
    d = tmp_path_factory.mktemp("vps")
    pki = d / "pki"
    subprocess.run(["bash", str(VPS / "gen-certs.sh"), "127.0.0.1", str(pki)], check=True, capture_output=True)
    s3g = d / "s3g"
    s3g.mkdir()
    for f in ("ca.crt", "server.crt", "server.key"):
        shutil.copy(pki / f, s3g / f)
    shutil.copy(VPS / "acl", s3g / "acl")
    subprocess.run([PASSWD, "-c", "-b", str(s3g / "passwd"), "mac", "macpw"], check=True, capture_output=True)
    subprocess.run([PASSWD, "-b", str(s3g / "passwd"), "app", "apppw"], check=True, capture_output=True)
    port = free_port()
    conf = (VPS / "mosquitto-s3g.conf").read_text().replace("@S3G_DIR@", str(s3g))
    conf = conf.replace("listener 8883 0.0.0.0", f"listener {port} 127.0.0.1")
    (d / "m.conf").write_text("persistence false\n" + conf)
    p = subprocess.Popen([MOSQUITTO, "-c", str(d / "m.conf")], stdout=open(d / "log", "w"), stderr=subprocess.STDOUT)
    wait_port(port)
    yield {"port": port, "ca": pki / "ca.crt", "dir": d}
    kill(p)


def client(b, user, pw, cid, ca=True):
    got, ok = [], threading.Event()
    c = mqtt.Client(callback_api_version=CallbackAPIVersion.VERSION2, client_id=cid, protocol=mqtt.MQTTv311)
    if user:
        c.username_pw_set(user, pw)
    c.tls_set(ca_certs=str(b["ca"]) if ca else None)
    c.on_connect = lambda cl, ud, fl, rc, pr: (ok.set() if not rc.is_failure else None)
    c.on_message = lambda cl, ud, m: got.append((m.topic, m.payload))
    try:
        c.connect("127.0.0.1", b["port"], 10)
    except Exception:
        return None, got
    c.loop_start()
    if not ok.wait(3):
        c.loop_stop()
        return None, got
    return c, got


def test_setup_scripts_syntax():
    for f in ("setup.sh", "gen-certs.sh"):
        subprocess.run(["bash", "-n", str(VPS / f)], check=True)


def test_auth_rejects(tls_broker):
    assert client(tls_broker, None, None, "anon")[0] is None, "匿名应被拒"
    assert client(tls_broker, "mac", "wrong", "bad")[0] is None, "错密码应被拒"
    assert client(tls_broker, "mac", "macpw", "noca", ca=False)[0] is None, "不带我们的 CA 校验不过自签证书"
    c, _ = client(tls_broker, "mac", "macpw", "good")
    assert c is not None
    c.disconnect()


def test_acl(tls_broker):
    mac, mac_got = client(tls_broker, "mac", "macpw", "acl-mac")
    app, app_got = client(tls_broker, "app", "apppw", "acl-app")
    spy, spy_got = client(tls_broker, "app", "apppw", "acl-spy")
    try:
        mac.subscribe([("s3g/+/up", 1), ("s3g/+/app", 1), ("s3g/+/down", 1)])
        app.subscribe("s3g/X1/down", 1)
        spy.subscribe([("s3g/+/up", 1), ("s3g/+/app", 1)])  # app 账号不许读 up/app
        time.sleep(0.5)
        app.publish("s3g/X1/up", b"\x01\x01\x00\x00hi", qos=1).wait_for_publish(3)
        app.publish("s3g/X1/app", b'{"online":1}', qos=1).wait_for_publish(3)
        mac.publish("s3g/X1/down", b'{"op":"mark"}', qos=1).wait_for_publish(3)
        app.publish("s3g/X1/down", b'{"op":"reboot"}', qos=1).wait_for_publish(3)  # app 不许写 down
        mac.publish("s3g/X1/up", b"fake", qos=1).wait_for_publish(3)  # mac 不许写 up
        app.publish("other/topic", b"x", qos=1).wait_for_publish(3)
        time.sleep(1)
        assert ("s3g/X1/up", b"\x01\x01\x00\x00hi") in mac_got
        assert ("s3g/X1/app", b'{"online":1}') in mac_got
        assert not [t for t, p in mac_got if p in (b"fake",)], "mac 写 up 应被拒"
        assert not [t for t, _ in mac_got if t.endswith("/down")], "mac 不读 down，app 写 down 应被拒"
        assert app_got == [("s3g/X1/down", b'{"op":"mark"}')]
        assert spy_got == [], "app 账号读不到 up/app"
    finally:
        for c in (mac, app, spy):
            c.disconnect()
            c.loop_stop()
