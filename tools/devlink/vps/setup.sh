#!/usr/bin/env bash
# 在 VPS（Debian 13）上用 root 跑。装 mosquitto（TLS 8883，账号 mac/app，按账号 ACL）和只读固件 HTTP 目录。
#   bash setup.sh <放 ca.crt/server.crt/server.key 的目录>
# 幂等：重跑只改有变化的文件，已有的密码不变。不碰 3x-ui/xray 和别的服务，不动 iptables；ufw 开着才加规则。
set -euo pipefail

PKI="${1:?用法：setup.sh <证书目录：ca.crt server.crt server.key>}"
HERE="$(cd "$(dirname "$0")" && pwd)"
MQTT_PORT=8883
HTTP_PORT="${S3G_HTTP_PORT:-8780}"
S3G_DIR=/etc/mosquitto/s3g
FW_DIR=/srv/s3g-fw
changed_mqtt=0
changed_http=0

die() { echo "错误：$*" >&2; exit 1; }
[ "$(id -u)" = 0 ] || die "要用 root 跑"
grep -qi debian /etc/os-release || die "只在 Debian 上测过"
for f in ca.crt server.crt server.key; do [ -f "$PKI/$f" ] || die "$PKI 里没有 $f（先在 Mac 上跑 gen-certs.sh）"; done

# 端口被别的程序占着就停，不抢（3x-ui/xray 常用 443/80/2053/8443 等，这里用 8883 和 8780）
port_owner() { ss -Hltnp "sport = :$1" 2>/dev/null | sed -n 's/.*users:(("\([^"]*\)".*/\1/p' | head -1; }
for pp in "$MQTT_PORT:mosquitto" "$HTTP_PORT:darkhttpd"; do
  p="${pp%%:*}"; want="${pp##*:}"; o="$(port_owner "$p")"
  if [ -n "$o" ] && [ "$o" != "$want" ]; then die "端口 $p 已被 $o 占用。换 HTTP 端口：S3G_HTTP_PORT=xxxx bash setup.sh …"; fi
done

need=()
command -v mosquitto >/dev/null || need+=(mosquitto)
command -v mosquitto_passwd >/dev/null || need+=(mosquitto-clients mosquitto)
command -v darkhttpd >/dev/null || need+=(darkhttpd)
if [ ${#need[@]} -gt 0 ]; then
  apt-get update -qq
  DEBIAN_FRONTEND=noninteractive apt-get install -y -qq "${need[@]}"
fi

# install_if_changed <源> <目标> <模式> <属主> <标志变量名>
install_if_changed() {
  local src="$1" dst="$2" mode="$3" own="$4" flag="$5"
  if [ ! -f "$dst" ] || ! cmp -s "$src" "$dst"; then
    install -m "$mode" -o "${own%%:*}" -g "${own##*:}" "$src" "$dst"
    printf -v "$flag" 1
    echo "更新 $dst"
  else
    chown "$own" "$dst"; chmod "$mode" "$dst"
  fi
}

install -d -m 750 -o root -g mosquitto "$S3G_DIR"
tmp="$(mktemp -d)"; trap 'rm -rf "$tmp"' EXIT

others="$(ls /etc/mosquitto/conf.d 2>/dev/null | grep -v -e '^s3g.conf$' -e '^README$' || true)"
[ -z "$others" ] || echo "注意：/etc/mosquitto/conf.d 里还有别的配置（$others），可能和这里的设置冲突"

sed "s#@S3G_DIR@#$S3G_DIR#g" "$HERE/mosquitto-s3g.conf" > "$tmp/s3g.conf"
install_if_changed "$tmp/s3g.conf" /etc/mosquitto/conf.d/s3g.conf 644 root:root changed_mqtt
install_if_changed "$HERE/acl" "$S3G_DIR/acl" 640 root:mosquitto changed_mqtt
install_if_changed "$PKI/ca.crt" "$S3G_DIR/ca.crt" 644 root:mosquitto changed_mqtt
install_if_changed "$PKI/server.crt" "$S3G_DIR/server.crt" 644 root:mosquitto changed_mqtt
install_if_changed "$PKI/server.key" "$S3G_DIR/server.key" 640 root:mosquitto changed_mqtt

# 账号：第一次随机生成密码，存 creds.txt；以后不变
CREDS="$S3G_DIR/creds.txt"
touch "$CREDS"; chmod 600 "$CREDS"; chown root:root "$CREDS"
[ -f "$S3G_DIR/passwd" ] || { install -m 640 -o root -g mosquitto /dev/null "$S3G_DIR/passwd"; }
for u in mac app; do
  if ! grep -q "^$u:" "$S3G_DIR/passwd"; then
    pw="$(grep "^$u " "$CREDS" | awk '{print $2}' || true)"
    [ -n "$pw" ] || { pw="$(head -c 18 /dev/urandom | base64 | tr -d '/+=')"; echo "$u $pw" >> "$CREDS"; }
    mosquitto_passwd -b "$S3G_DIR/passwd" "$u" "$pw"
    changed_mqtt=1
    echo "新建账号 $u"
  fi
done
chown root:mosquitto "$S3G_DIR/passwd"; chmod 640 "$S3G_DIR/passwd"

# 固件目录：上传账号（root，经 scp）可写，HTTP 服务只读
install -d -m 755 -o root -g root "$FW_DIR"
sed -e "s#@HTTP_PORT@#$HTTP_PORT#g" -e "s#@DARKHTTPD@#$(command -v darkhttpd)#g" "$HERE/s3g-fw-http.service" > "$tmp/s3g-fw-http.service"
install_if_changed "$tmp/s3g-fw-http.service" /etc/systemd/system/s3g-fw-http.service 644 root:root changed_http

systemctl daemon-reload
systemctl enable -q mosquitto s3g-fw-http
if [ "$changed_mqtt" = 1 ] || ! systemctl is-active -q mosquitto; then
  systemctl restart mosquitto || { journalctl -u mosquitto -n 30 --no-pager; die "mosquitto 起不来"; }
fi
if [ "$changed_http" = 1 ] || ! systemctl is-active -q s3g-fw-http; then
  systemctl restart s3g-fw-http || { journalctl -u s3g-fw-http -n 30 --no-pager; die "固件 HTTP 起不来"; }
fi

if command -v ufw >/dev/null && ufw status | grep -q "Status: active"; then
  ufw allow "$MQTT_PORT/tcp" >/dev/null && ufw allow "$HTTP_PORT/tcp" >/dev/null && echo "ufw 已放行 $MQTT_PORT、$HTTP_PORT"
fi

sleep 1
ss -Hltn "sport = :$MQTT_PORT" | grep -q . || die "mosquitto 没在 $MQTT_PORT 上监听"
ss -Hltn "sport = :$HTTP_PORT" | grep -q . || die "固件 HTTP 没在 $HTTP_PORT 上监听"
echo
echo "完成。要在云厂商安全组/防火墙放行 TCP $MQTT_PORT（MQTT over TLS）和 $HTTP_PORT（固件下载）。"
echo "账号密码在 $CREDS（mac 给 Mac 的 config.toml，app 给安卓 App）。"
echo "固件目录 $FW_DIR，Mac 的 [ota] upload_target = \"<ssh 别名>:$FW_DIR\"，http_base = \"http://<VPS>:$HTTP_PORT\""
