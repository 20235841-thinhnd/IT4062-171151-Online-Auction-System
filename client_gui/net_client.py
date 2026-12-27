#!/usr/bin/env python3
"""
Thread-safe Asynchronous TCP Socket Client for Python GUI (Tkinter).

Kiến trúc:
- Luồng nền (daemon thread) đọc luồng byte từ TCP socket, gom vào bytearray
  và tách từng thông điệp hoàn chỉnh kết thúc bằng CRLF (\\r\\n).
- Hàng đợi queue.Queue đẩy các đối tượng ServerMessage về luồng giao diện chính
  an toàn luồng (không gây treo UI hoặc xung đột bộ nhớ giữa các thread).
- Khóa threading.Lock bảo vệ thao tác gửi lệnh (send_command) và trạng thái kết nối.
"""

from dataclasses import dataclass, field
import queue
import socket
import threading
from typing import List, Optional

PROTOCOL_DELIMITER = b"\r\n"
DEFAULT_MAX_LINE_LENGTH = 8192
DEFAULT_MAX_BUFFER_SIZE = 65536


@dataclass
class ServerMessage:
    """Cấu trúc dữ liệu đại diện cho một dòng phản hồi hoặc thông báo từ Server."""

    kind: str  # "OK", "ERR", "NOTIFY", "DISCONNECTED", "UNKNOWN"
    raw: str
    fields: List[str] = field(default_factory=list)
    status_code: Optional[int] = None
    event: Optional[str] = None

    @classmethod
    def parse(cls, raw_line: str) -> "ServerMessage":
        fields = raw_line.split("|")
        prefix = fields[0] if fields else ""

        if prefix in ("OK", "ERR"):
            code: Optional[int] = None
            if len(fields) >= 2:
                try:
                    code = int(fields[1])
                except ValueError:
                    code = None
            return cls(
                kind=prefix,
                raw=raw_line,
                fields=fields,
                status_code=code,
                event=None,
            )

        if prefix == "NOTIFY":
            event_name = fields[1] if len(fields) >= 2 else None
            return cls(
                kind="NOTIFY",
                raw=raw_line,
                fields=fields,
                status_code=None,
                event=event_name,
            )

        return cls(
            kind="UNKNOWN",
            raw=raw_line,
            fields=fields,
            status_code=None,
            event=None,
        )

    @property
    def message_text(self) -> str:
        """Lấy phần nội dung mô tả cuối cùng của phản hồi OK/ERR."""
        if len(self.fields) >= 3:
            return self.fields[-1]
        return self.raw


class AsyncAuctionClient:
    """Lớp kết nối TCP bất đồng bộ dành cho ứng dụng giao diện Python."""

    def __init__(
        self,
        max_line_length: int = DEFAULT_MAX_LINE_LENGTH,
        max_buffer_size: int = DEFAULT_MAX_BUFFER_SIZE,
    ) -> None:
        self.max_line_length = max_line_length
        self.max_buffer_size = max_buffer_size

        self._sock: Optional[socket.socket] = None
        self._recv_thread: Optional[threading.Thread] = None
        self._state_lock = threading.Lock()
        self._send_lock = threading.Lock()
        self._running = False

        # Hàng đợi thread-safe lưu toàn bộ thông điệp nhận được từ luồng nền
        self.incoming_queue: "queue.Queue[ServerMessage]" = queue.Queue()

    @property
    def is_connected(self) -> bool:
        with self._state_lock:
            return self._running and self._sock is not None

    def connect(self, host: str = "127.0.0.1", port: int = 8080, timeout: float = 5.0) -> None:
        """Mở kết nối TCP tới Server và khởi chạy luồng nền đọc dữ liệu."""
        if self.is_connected:
            self.disconnect(send_quit=False)

        # Xóa sạch thông điệp tồn đọng từ phiên cũ (nếu có)
        self.drain_messages()

        sock = socket.create_connection((host, port), timeout=timeout)
        sock.settimeout(1.0)  # Timeout ngắn giúp luồng nền kiểm tra cờ dừng định kỳ

        with self._state_lock:
            self._sock = sock
            self._running = True

        self._recv_thread = threading.Thread(
            target=self._recv_loop,
            name="AuctionNetRecvThread",
            daemon=True,
        )
        self._recv_thread.start()

    def disconnect(self, send_quit: bool = True) -> None:
        """Đóng kết nối TCP và dừng luồng nền an toàn."""
        if send_quit and self.is_connected:
            try:
                self.send_command("QUIT")
            except OSError:
                pass

        with self._state_lock:
            was_running = self._running
            self._running = False
            sock = self._sock
            self._sock = None

        if sock is not None:
            try:
                sock.shutdown(socket.SHUT_RDWR)
            except OSError:
                pass
            try:
                sock.close()
            except OSError:
                pass

        if (
            was_running
            and self._recv_thread is not None
            and self._recv_thread.is_alive()
            and threading.current_thread() is not self._recv_thread
        ):
            self._recv_thread.join(timeout=2.0)
        self._recv_thread = None

    def send_command(self, command: str) -> None:
        """
        Gửi một câu lệnh chuẩn hóa xuống Server, tự động gắn \\r\\n ở cuối.
        An toàn khi gọi từ bất kỳ luồng nào.
        """
        clean_cmd = command.rstrip("\r\n")
        if not clean_cmd:
            raise ValueError("Command cannot be empty")
        if "\r" in clean_cmd or "\n" in clean_cmd:
            raise ValueError("Command cannot contain embedded CR or LF characters")

        payload = f"{clean_cmd}\r\n".encode("utf-8")
        if len(payload) > min(1024, self.max_line_length):
            raise ValueError(f"Command exceeds max line length ({min(1024, self.max_line_length)} bytes)")

        with self._send_lock:
            with self._state_lock:
                sock = self._sock if self._running else None
            if sock is None:
                raise ConnectionError("Not connected to server")
            sock.sendall(payload)

    def get_message(
        self, block: bool = False, timeout: Optional[float] = None
    ) -> Optional[ServerMessage]:
        """Lấy 1 thông điệp từ hàng đợi (non-blocking mặc định để dùng trong Tkinter)."""
        try:
            return self.incoming_queue.get(block=block, timeout=timeout)
        except queue.Empty:
            return None

    def drain_messages(self) -> List[ServerMessage]:
        """Rút toàn bộ thông điệp đang chờ trong hàng đợi trong một lượt gọi."""
        messages: List[ServerMessage] = []
        while True:
            try:
                messages.append(self.incoming_queue.get_nowait())
            except queue.Empty:
                break
        return messages

    def _emit_disconnect(self, reason: str) -> None:
        with self._state_lock:
            already_stopped = not self._running
            self._running = False
            sock = self._sock
            self._sock = None

        if sock is not None:
            try:
                sock.close()
            except OSError:
                pass

        if not already_stopped:
            self.incoming_queue.put(
                ServerMessage(
                    kind="DISCONNECTED",
                    raw=f"DISCONNECTED|{reason}",
                    fields=["DISCONNECTED", reason],
                )
            )

    def _recv_loop(self) -> None:
        """Luồng nền liên tục nhận byte-stream từ socket và tách dòng theo \\r\\n."""
        recv_buffer = bytearray()

        while True:
            with self._state_lock:
                if not self._running or self._sock is None:
                    break
                sock = self._sock

            try:
                chunk = sock.recv(4096)
            except socket.timeout:
                continue
            except OSError as exc:
                self._emit_disconnect(f"SOCKET_ERROR: {exc}")
                return

            if not chunk:
                self._emit_disconnect("SERVER_CLOSED_CONNECTION")
                return

            recv_buffer.extend(chunk)
            if len(recv_buffer) > self.max_buffer_size:
                self._emit_disconnect("BUFFER_OVERFLOW")
                return

            # Tách tất cả các dòng hoàn chỉnh kết thúc bằng \r\n (xử lý dính gói)
            while True:
                delim_idx = recv_buffer.find(PROTOCOL_DELIMITER)
                if delim_idx == -1:
                    if len(recv_buffer) >= self.max_line_length:
                        self._emit_disconnect("LINE_TOO_LONG")
                        return
                    break

                if delim_idx + len(PROTOCOL_DELIMITER) > self.max_line_length:
                    self._emit_disconnect("LINE_TOO_LONG")
                    return

                raw_bytes = bytes(recv_buffer[:delim_idx])
                del recv_buffer[: delim_idx + len(PROTOCOL_DELIMITER)]

                raw_line = raw_bytes.decode("utf-8", errors="replace")
                if raw_line:
                    self.incoming_queue.put(ServerMessage.parse(raw_line))

    # -------------------------------------------------------------------------
    # Các phương thức tiện ích đóng gói sẵn lệnh nghiệp vụ cho tầng GUI
    # -------------------------------------------------------------------------
    def register(self, username: str, password: str) -> None:
        self.send_command(f"REGISTER|{username}|{password}")

    def login(self, username: str, password: str) -> None:
        self.send_command(f"LOGIN|{username}|{password}")

    def logout(self) -> None:
        self.send_command("LOGOUT")

    def create_room(self, room_name: str) -> None:
        self.send_command(f"CREATE_ROOM|{room_name}")

    def list_rooms(self) -> None:
        self.send_command("LIST_ROOMS")

    def join_room(self, room_id: int) -> None:
        self.send_command(f"JOIN_ROOM|{room_id}")

    def leave_room(self) -> None:
        self.send_command("LEAVE_ROOM")

    def add_item(
        self,
        room_id: int,
        name: str,
        start_price: int,
        buy_now_price: int,
        description: str = "",
    ) -> None:
        self.send_command(
            f"ADD_ITEM|{room_id}|{name}|{start_price}|{buy_now_price}"
            + (f"|{description}" if description else "")
        )

    def del_item(self, room_id: int, item_id: int) -> None:
        self.send_command(f"DEL_ITEM|{room_id}|{item_id}")

    def get_item(self, room_id: int, item_id: int, with_time: bool = False) -> None:
        suffix = "|TIME" if with_time else ""
        self.send_command(f"GET_ITEM|{room_id}|{item_id}{suffix}")

    def list_items(self, room_id: int) -> None:
        self.send_command(f"LIST_ITEMS|{room_id}")

    def start_auction(self, room_id: int) -> None:
        self.send_command(f"START_AUCTION|{room_id}")

    def bid(self, room_id: int, item_id: int, amount: int) -> None:
        self.send_command(f"BID|{room_id}|{item_id}|{amount}")

    def buy_now(self, room_id: int, item_id: int) -> None:
        self.send_command(f"BUY_NOW|{room_id}|{item_id}")

    def ping(self) -> None:
        self.send_command("PING")


if __name__ == "__main__":
    # Kiểm thử nhanh luồng kết nối, gửi lệnh và đọc hàng đợi bất đồng bộ
    import sys

    target_host = sys.argv[1] if len(sys.argv) >= 2 else "127.0.0.1"
    target_port = int(sys.argv[2]) if len(sys.argv) >= 3 else 8080

    client = AsyncAuctionClient()
    client.connect(target_host, target_port)
    welcome = client.get_message(block=True, timeout=3.0)
    print("Welcome:", welcome)

    client.ping()
    pong = client.get_message(block=True, timeout=3.0)
    print("Ping response:", pong)

    client.disconnect(send_quit=True)
    print("Disconnected cleanly.")