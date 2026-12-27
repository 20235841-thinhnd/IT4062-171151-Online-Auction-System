#!/usr/bin/env python3
"""
End-to-End (E2E) Multi-Client Integration Test for Online Auction System.
Tự động khởi chạy ./bin/server --fast-timer và kiểm thử toàn bộ luồng đấu giá
với 3 kết nối đồng thời (1 chủ phòng + 2 người đấu giá).
"""

from local_server import local_server
from pathlib import Path
import socket
import os
import select
import subprocess
import sys
import time


class AuctionTestClient:
    """Client TCP mô phỏng giao thức phân tách dòng \\r\\n của hệ thống đấu giá."""

    def __init__(self, name: str, address):
        self.name = name
        self.sock = socket.create_connection(address, timeout=5.0)
        self.buf = b""
        self.notifications = []

    def close(self):
        try:
            self.sock.close()
        except OSError:
            pass

    def send_cmd(self, cmd: str):
        payload = f"{cmd}\r\n".encode("utf-8")
        self.sock.sendall(payload)

    def _recv_raw_line(self, timeout: float = 5.0) -> str:
        self.sock.settimeout(timeout)
        deadline = time.monotonic() + timeout
        while b"\r\n" not in self.buf:
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                raise TimeoutError(f"[{self.name}] Timeout waiting for line from server")
            self.sock.settimeout(remaining)
            chunk = self.sock.recv(4096)
            if not chunk:
                raise ConnectionError(f"[{self.name}] Server closed connection unexpectedly")
            self.buf += chunk

        line, self.buf = self.buf.split(b"\r\n", 1)
        return line.decode("utf-8", errors="replace")

    def expect_response(self, expected_prefix: str, timeout: float = 5.0) -> str:
        """
        Đọc phản hồi trực tiếp (OK|... hoặc ERR|...).
        Nếu có gói NOTIFY|... xen ngang trước đó, tự động cất vào hàng đợi notifications.
        """
        deadline = time.monotonic() + timeout
        while True:
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                raise TimeoutError(
                    f"[{self.name}] Timeout waiting for response '{expected_prefix}'"
                )
            line = self._recv_raw_line(timeout=remaining)
            if line.startswith("NOTIFY|"):
                self.notifications.append(line)
                continue
            assert line.startswith(expected_prefix), (
                f"[{self.name}] Expected prefix '{expected_prefix}', got '{line}'"
            )
            return line

    def wait_for_notification(self, substring: str, timeout: float = 15.0) -> str:
        """Chờ thông báo broadcast NOTIFY|... chứa chuỗi chỉ định."""
        for idx, msg in enumerate(self.notifications):
            if substring in msg:
                return self.notifications.pop(idx)

        deadline = time.monotonic() + timeout
        while True:
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                raise TimeoutError(
                    f"[{self.name}] Timeout waiting for notification containing '{substring}'. "
                    f"Buffered notifications: {self.notifications}"
                )
            line = self._recv_raw_line(timeout=remaining)
            if line.startswith("NOTIFY|"):
                if substring in line:
                    return line
                self.notifications.append(line)


def check_cli(address):
    """Keep stdin open until the CLI has displayed each server reply."""
    with subprocess.Popen(["./bin/client", address[0], str(address[1])],
                          stdin=subprocess.PIPE, stdout=subprocess.PIPE) as cli:
        try:
            for command, expected in [(b"PING", b"OK|200|PONG"), (b"QUIT", b"OK|200|Goodbye")]:
                cli.stdin.write(command + b"\n")
                cli.stdin.flush()
                output = b""
                deadline = time.monotonic() + 5
                while expected not in output:
                    remaining = deadline - time.monotonic()
                    if remaining <= 0 or not select.select([cli.stdout], [], [], remaining)[0]:
                        raise TimeoutError((command, output))
                    chunk = os.read(cli.stdout.fileno(), 4096)
                    if not chunk:
                        raise AssertionError((command, output))
                    output += chunk
            assert cli.wait(timeout=5) == 0
        finally:
            if cli.poll() is None:
                cli.kill()


def run_e2e_tests():
    clients = []
    path = Path("build/e2e.log")
    with local_server(path) as address:
        try:
            check_cli(address)
            exercise(clients, address)
        finally:
            for client in clients:
                client.close()
    log = path.read_text()
    for event in ("START", "LOGIN", "ADD_ITEM", "BID", "ITEM_SOLD", "BUY_NOW", "STOP"):
        assert f"[ACTION: {event}]" in log, event
    assert log.count("[ACTION: COUNTDOWN]") == 6
    assert "[ACTION: ITEM_UNSOLD]" in log
    assert "pass123" not in log
    print("E2E OK • Đã kiểm tra build/e2e.log")


def exercise(clients, address):
    print("[1/10] Server --fast-timer đã khởi động trên cổng tạm.")

    # Kết nối đồng thời 3 client chính
    owner = AuctionTestClient("Owner", address)
    bidder1 = AuctionTestClient("Bidder1", address)
    bidder2 = AuctionTestClient("Bidder2", address)
    clients.extend([owner, bidder1, bidder2])

    for c in clients:
        c.expect_response("OK|200|Connected")
    print("[2/10] Kết nối thành công 3 Client (Owner, Bidder1, Bidder2).")

    # Đăng ký tài khoản & kiểm tra chặn trùng username
    owner.send_cmd("REGISTER|e2e_owner|pass123")
    owner.expect_response("OK|201|")

    bidder1.send_cmd("REGISTER|e2e_bidder1|pass123")
    bidder1.expect_response("OK|201|")

    bidder2.send_cmd("REGISTER|e2e_bidder2|pass123")
    bidder2.expect_response("OK|201|")

    bidder2.send_cmd("REGISTER|e2e_bidder2|otherpass")
    bidder2.expect_response("ERR|4012|")
    print("[3/10] Đăng ký tài khoản và chặn trùng username hoạt động chính xác.")

    # Đăng nhập & kiểm tra chặn đăng nhập trùng trên thiết bị thứ 2
    owner.send_cmd("LOGIN|e2e_owner|pass123")
    owner.expect_response("OK|200|Welcome e2e_owner")

    bidder1.send_cmd("LOGIN|e2e_bidder1|pass123")
    bidder1.expect_response("OK|200|Welcome e2e_bidder1")

    bidder2.send_cmd("LOGIN|e2e_bidder2|pass123")
    bidder2.expect_response("OK|200|Welcome e2e_bidder2")

    dup_client = AuctionTestClient("DupSession", address)
    dup_client.expect_response("OK|200|Connected")
    dup_client.send_cmd("LOGIN|e2e_bidder1|pass123")
    dup_client.expect_response("ERR|4013|")
    dup_client.close()
    print("[4/10] Đăng nhập và chặn đăng nhập trùng 2 thiết bị hoạt động chính xác.")

    # Tạo phòng & tham gia phòng
    owner.send_cmd("CREATE_ROOM|Phong_Dau_Gia_E2E")
    owner.expect_response("OK|201|1|")

    bidder1.send_cmd("LIST_ROOMS")
    rooms_resp = bidder1.expect_response("OK|200|")
    assert "1:Phong_Dau_Gia_E2E:e2e_owner" in rooms_resp

    owner.send_cmd("JOIN_ROOM|1")
    owner.expect_response("OK|200|Joined room 1")

    bidder1.send_cmd("JOIN_ROOM|1")
    bidder1.expect_response("OK|200|Joined room 1")
    owner.wait_for_notification("USER_JOINED|e2e_bidder1")

    bidder2.send_cmd("JOIN_ROOM|1")
    bidder2.expect_response("OK|200|Joined room 1")
    owner.wait_for_notification("USER_JOINED|e2e_bidder2")
    bidder1.wait_for_notification("USER_JOINED|e2e_bidder2")
    print("[5/10] Tạo phòng, liệt kê phòng và tham gia phòng kèm broadcast thành công.")

    # Đăng 3 vật phẩm & xóa 1 vật phẩm đang PENDING
    owner.send_cmd("ADD_ITEM|1|MacBook_Pro_M4|20000000|35000000|Ban_16GB_512GB")
    owner.expect_response("OK|201|1|")

    owner.send_cmd("ADD_ITEM|1|iPhone_16_Pro|15000000|25000000|Titan_Sa_Mac")
    owner.expect_response("OK|201|2|")

    owner.send_cmd("ADD_ITEM|1|Vat_Pham_Tam|100000|300000|Se_Bi_Xoa")
    owner.expect_response("OK|201|3|")

    owner.send_cmd("DEL_ITEM|1|3")
    owner.expect_response("OK|200|")
    print("[6/10] Đăng vật phẩm và xóa vật phẩm PENDING thành công.")

    # Bắt đầu phiên đấu giá & chặn xóa vật phẩm đang ACTIVE
    owner.send_cmd("START_AUCTION|1")
    owner.expect_response("OK|200|1|")
    for c in clients:
        c.wait_for_notification("NEW_ITEM|1|MacBook_Pro_M4|20000000|35000000")

    owner.send_cmd("DEL_ITEM|1|1")
    owner.expect_response("ERR|4090|")
    print("[7/10] Khởi động phiên đấu giá, broadcast sàn và chặn xóa vật phẩm ACTIVE thành công.")

    # Kiểm tra luật tố giá (+10.000đ, chặn chủ phòng) & nhận broadcast NEW_BID
    owner.send_cmd("BID|1|1|21000000")
    owner.expect_response("ERR|4094|")

    bidder1.send_cmd("BID|1|1|20005000")
    bidder1.expect_response("ERR|4092|")

    bidder1.send_cmd("BID|1|1|20500000")
    bidder1.expect_response("OK|200|1|20500000|")
    for c in clients:
        c.wait_for_notification("NEW_BID|1|e2e_bidder1|20500000")

    bidder2.send_cmd("BID|1|1|21000000")
    bidder2.expect_response("OK|200|1|21000000|")
    for c in clients:
        c.wait_for_notification("NEW_BID|1|e2e_bidder2|21000000")
    print("[8/10] Kiểm soát bước giá +10.000đ và đẩy thông báo NEW_BID thời gian thực thành công.")

    # Chờ đếm ngược fast-timer (10s chờ + 3 lần cảnh báo cách nhau 3s -> ~19s)
    print("[9/10] Đang chờ bộ đếm ngược fast-timer phát 3 lần cảnh báo và tự động chốt đơn (~19s)...")
    for attempt in (1, 2, 3):
        for c in clients:
            c.wait_for_notification(
                f"COUNTDOWN|{attempt}|1|21000000|e2e_bidder2", timeout=14.0
            )
        print(f"       -> Đã nhận cảnh báo lần {attempt}/3 trên toàn bộ client.")

    for c in clients:
        c.wait_for_notification("ITEM_SOLD|1|e2e_bidder2|21000000|TIMEOUT", timeout=6.0)
        c.wait_for_notification("NEW_ITEM|2|iPhone_16_Pro|15000000|25000000", timeout=5.0)
    print("       -> Vật phẩm #1 chốt đơn tự động cho e2e_bidder2; vật phẩm #2 đã lên sàn!")

    # Mua ngay (BUY_NOW) vật phẩm thứ 2
    bidder1.send_cmd("BUY_NOW|1|2")
    bidder1.expect_response("OK|200|2|25000000|")
    for c in clients:
        c.wait_for_notification("ITEM_SOLD|2|e2e_bidder1|25000000|BUY_NOW", timeout=5.0)
    print("[10/10] Mua ngay (BUY_NOW) vật phẩm #2 và đồng bộ kết quả thành công.")

    # Item 3 was removed. A late joiner can still fetch item 4's description.
    bidder2.send_cmd("LEAVE_ROOM")
    bidder2.expect_response("OK|200|")
    owner.send_cmd("ADD_ITEM|1|Book|100000|500000|Edition 2")
    owner.expect_response("OK|201|4|")
    owner.send_cmd("ADD_ITEM|1|Watch|200000|600000|")
    owner.expect_response("OK|201|5|")
    owner.send_cmd("START_AUCTION|1")
    owner.expect_response("OK|200|4|")
    bidder2.send_cmd("CREATE_ROOM|Second")
    bidder2.expect_response("OK|201|2|")
    bidder2.send_cmd("JOIN_ROOM|2")
    bidder2.expect_response("OK|200|")
    bidder2.send_cmd("JOIN_ROOM|1")
    bidder2.expect_response("ERR|4031|")
    bidder2.send_cmd("BUY_NOW|1|4")
    bidder2.expect_response("ERR|4032|")
    bidder2.send_cmd("GET_ITEM|1|4")
    bidder2.expect_response("ERR|4032|")
    bidder2.send_cmd("LEAVE_ROOM")
    bidder2.expect_response("OK|200|")
    bidder2.send_cmd("JOIN_ROOM|1")
    bidder2.expect_response("OK|200|")
    bidder2.send_cmd("GET_ITEM|1|4")
    bidder2.expect_response("OK|200|4|Book|100000|100000|500000|ACTIVE|NONE|Edition 2")
    for c in clients:
        c.wait_for_notification("ITEM_UNSOLD|4|NONE|100000|TIMEOUT", timeout=26)
        c.wait_for_notification("NEW_ITEM|5|Watch|200000|600000", timeout=5)
    bidder2.send_cmd("GET_ITEM|1|4")
    bidder2.expect_response("OK|200|4|Book|100000|100000|500000|UNSOLD|NONE|Edition 2")
    print("GET_ITEM, ITEM_UNSOLD and FIFO advance OK")

    # Đăng xuất & thoát sạch sẽ
    for c in clients:
        c.send_cmd("LOGOUT")
        c.expect_response("OK|200|Logged out")
        c.send_cmd("QUIT")
        c.expect_response("OK|200|Goodbye")




if __name__ == "__main__":
    try:
        run_e2e_tests()
    except Exception as exc:
        print(f"\n[E2E FAILED] {exc}", file=sys.stderr)
        sys.exit(1)
