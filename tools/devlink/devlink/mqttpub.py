"""一次性发一条下行命令（mcp 的 send / push_ota 用）。不用 bridge 的持久会话 client_id，免得把 bridge 踢下线。"""

from __future__ import annotations

import json
import os

import paho.mqtt.client as mqtt
from paho.mqtt.enums import CallbackAPIVersion

from . import proto
from .config import Config


class PublishError(Exception):
    pass


def publish_down(cfg: Config, dev: str, cmd: dict, timeout: float = 10, allow_ota: bool = False) -> str:
    """allow_ota 只有 push_ota 传：别的调用方发不出 ota 命令。"""
    if cmd.get("op") == "ota" and not allow_ota:
        raise PublishError("ota 命令只能由 push_ota 发")
    payload = json.dumps(cmd, separators=(",", ":"), ensure_ascii=False)
    b = cfg.broker
    c = mqtt.Client(
        callback_api_version=CallbackAPIVersion.VERSION2,
        client_id=f"{b.client_id}-pub-{os.getpid()}",
        clean_session=True,
        protocol=mqtt.MQTTv311,
    )
    if b.username:
        c.username_pw_set(b.username, b.password)
    if b.ca:
        c.tls_set(ca_certs=str(b.ca))
    try:
        c.connect(b.host, b.port, keepalive=15)
    except OSError as e:
        raise PublishError(f"连不上 broker {b.host}:{b.port}：{e}") from e
    c.loop_start()
    try:
        info = c.publish(proto.topic_down(dev), payload, qos=1)
        info.wait_for_publish(timeout)
        if not info.is_published():
            raise PublishError(f"{timeout} 秒内 broker 没确认（QoS1 PUBACK）")
    finally:
        c.disconnect()
        c.loop_stop()
    return payload
