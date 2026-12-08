#!/usr/bin/env bash
# 在 Mac 上跑：生成自签 CA 和 VPS 的服务器证书。CA 私钥只留在 Mac。
#   bash tools/devlink/vps/gen-certs.sh <VPS 的域名或 IP> [输出目录，默认 ~/.s3gate-devlink/pki]
# 幂等：CA 已有就复用；服务器证书的名字没变且没过期就不重签。
set -euo pipefail
host="${1:?用法：gen-certs.sh <VPS 域名或 IP> [输出目录]}"
out="${2:-$HOME/.s3gate-devlink/pki}"
mkdir -p "$out"
chmod 700 "$out"
cd "$out"

if [ ! -f ca.key ]; then
  openssl req -x509 -newkey rsa:3072 -nodes -keyout ca.key -out ca.crt -days 3650 -subj "/CN=S3-Gate devlink CA" 2>/dev/null
  chmod 600 ca.key
  echo "新建 CA：$out/ca.crt"
fi

if [[ "$host" =~ ^[0-9]+\.[0-9]+\.[0-9]+\.[0-9]+$ ]]; then san="IP:$host"; else san="DNS:$host"; fi
if [ -f server.crt ] && [ "$(cat server.san 2>/dev/null)" = "$san" ] && openssl x509 -in server.crt -checkend 2592000 -noout >/dev/null; then
  echo "服务器证书已有（$san），不重签"
else
  openssl req -newkey rsa:2048 -nodes -keyout server.key -out server.csr -subj "/CN=$host" 2>/dev/null
  printf 'subjectAltName=%s\nextendedKeyUsage=serverAuth\n' "$san" > server.ext
  openssl x509 -req -in server.csr -CA ca.crt -CAkey ca.key -CAcreateserial -out server.crt -days 825 -extfile server.ext 2>/dev/null
  echo "$san" > server.san
  rm -f server.csr server.ext
  chmod 600 server.key
  echo "签好服务器证书：$san"
fi
if [ -z "${2:-}" ]; then
  cp ca.crt "$HOME/.s3gate-devlink/ca.crt"
  echo "已复制 CA 到 ~/.s3gate-devlink/ca.crt（config.toml 里 ca = \"ca.crt\"）。App 也要内置这个 ca.crt"
fi
echo "要传到 VPS 的：$out/ca.crt $out/server.crt $out/server.key"
