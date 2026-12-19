#!/usr/bin/python3
"""Ответчик времени и проверки связи для окна АРГОН на физическом Неоне."""

import argparse
import socket
from datetime import datetime
from ipaddress import IPv4Address


def serve_client(conn, legacy=False):
    def send_time():
        stamp = datetime.now().astimezone().strftime("%Y-%m-%d %H:%M:%S %z")
        send(("MAC " if legacy else "EVM ") + stamp)

    def send(text):
        conn.sendall((text + "\r\n").encode("ascii"))
        print("ЭВМ → Неон ", text, flush=True)

    conn.settimeout(300)
    send_time()
    with conn.makefile("rb") as stream:
        while True:
            raw = stream.readline(256)
            if not raw or not raw.endswith(b"\n"):
                return
            line = raw.rstrip(b"\r\n")
            if not line:
                continue
            print("Неон → ЭВМ ", repr(line), flush=True)
            if line.strip().upper() == b"TIME":
                send_time()
            else:
                visible = "".join(chr(c) if 32 <= c < 127 else "." for c in line[:40])
                send("ACK " + visible)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--peer", type=IPv4Address, required=True,
                        help="IPv4-адрес платы АРГОН")
    parser.add_argument("--port", type=int, default=9000,
                        metavar="ПОРТ", help="TCP-порт на ЭВМ")
    parser.add_argument("--legacy", action="store_true", help="Совместимость со старыми выпусками ОС")
    args = parser.parse_args()
    if not 1 <= args.port <= 65535:
        parser.error("Порт должен быть от 1 до 65535")
    peer = str(args.peer)
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as route:
        route.connect((peer, args.port))
        local = route.getsockname()[0]
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as server:
        server.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        server.bind((local, args.port))
        server.listen(2)
        print("На Неоне откройте АРГОН и введите", flush=True)
        request = "Время с Мак" if args.legacy else "Получить время с ЭВМ"
        print(f"  Соединись {local}:{args.port}\n  {request}", flush=True)
        print(f"Ожидаю плату {peer}. Для выхода нажмите Ctrl+C.", flush=True)
        while True:
            conn, address = server.accept()
            with conn:
                if address[0] != peer:
                    continue
                print("Подключился Неон", address[0], flush=True)
                try:
                    serve_client(conn, args.legacy)
                except OSError as error:
                    print("Сеанс завершён.", error, flush=True)


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        pass
    except OSError as error:
        raise SystemExit(f"Не удалось открыть сетевой ответчик. {error}")
