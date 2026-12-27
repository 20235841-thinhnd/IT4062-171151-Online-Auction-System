#!/usr/bin/env python3
from datetime import datetime
from math import ceil
from time import monotonic
import tkinter as tk
from tkinter import messagebox, ttk
from typing import Dict, Optional

try:
    from client_gui.net_client import AsyncAuctionClient, ServerMessage
except ImportError:
    from net_client import AsyncAuctionClient, ServerMessage

MIN_BID_INCREMENT = 10000
POLL_INTERVAL_MS = 100


def format_vnd(amount: int) -> str:
    return f"{amount:,} đ".replace(",", ".")


def parse_price(raw: str) -> Optional[int]:
    cleaned = raw.strip().replace(".", "").replace(",", "").replace(" ", "")
    if not cleaned or not cleaned.isdigit():
        return None
    val = int(cleaned)
    return val if val > 0 else None


class AuctionApp:
    def __init__(self, root: tk.Tk) -> None:
        self.root = root
        self.root.title("Online Auction System - Desktop Client")
        self.root.geometry("1040x720")
        self.root.minsize(900, 620)

        self.client = AsyncAuctionClient()
        self._poll_job: Optional[str] = None

        self.username: Optional[str] = None
        self.current_room_id: Optional[int] = None
        self.current_room_name: str = ""
        self.current_room_owner: str = ""
        self._pending_room: Optional[Dict[str, str]] = None
        self._last_list_kind: str = "rooms"

        self.rooms_by_id: Dict[int, Dict[str, str]] = {}
        self.items_by_id: Dict[int, Dict[str, object]] = {}
        self.active_item_id: Optional[int] = None

        self.host_var = tk.StringVar(value="127.0.0.1")
        self.port_var = tk.StringVar(value="8080")
        self.conn_status_var = tk.StringVar(value="Chưa kết nối tới Server")
        self.username_var = tk.StringVar()
        self.password_var = tk.StringVar()

        self.new_room_name_var = tk.StringVar()
        self.lobby_user_var = tk.StringVar(value="")

        self.room_header_var = tk.StringVar(value="")
        self.room_role_var = tk.StringVar(value="")

        self.active_title_var = tk.StringVar(value="Chưa có vật phẩm nào đang đấu giá")
        self.deadline = None
        self.clock_var = tk.StringVar()
        self.active_desc_var = tk.StringVar(value="")
        self.active_start_var = tk.StringVar(value="Khởi điểm: -")
        self.active_price_var = tk.StringVar(value="Giá hiện tại: -")
        self.active_buy_now_var = tk.StringVar(value="Mua ngay: -")
        self.active_leader_var = tk.StringVar(value="Người dẫn đầu: -")
        self.custom_bid_var = tk.StringVar()

        self.item_name_var = tk.StringVar()
        self.item_start_var = tk.StringVar()
        self.item_buy_now_var = tk.StringVar()
        self.item_desc_var = tk.StringVar()

        self.status_bar_var = tk.StringVar(value="Sẵn sàng")

        self._configure_styles()
        self._build_auth_frame()
        self._build_lobby_frame()
        self._build_room_frame()
        self._build_status_bar()

        self._show_frame("auth")
        self.root.protocol("WM_DELETE_WINDOW", self._on_close)
        self._poll_job = self.root.after(POLL_INTERVAL_MS, self._poll_messages)

    def _configure_styles(self) -> None:
        style = ttk.Style(self.root)
        if "clam" in style.theme_names():
            style.theme_use("clam")
        style.configure("Title.TLabel", font=("TkDefaultFont", 16, "bold"))
        style.configure("Price.TLabel", font=("TkDefaultFont", 18, "bold"), foreground="#1b5e20")
        style.configure("Header.TLabel", font=("TkDefaultFont", 11, "bold"))
        style.configure("Role.TLabel", font=("TkDefaultFont", 10, "bold"), foreground="#0d47a1")

    def _build_auth_frame(self) -> None:
        self.auth_frame = ttk.Frame(self.root, padding=24)

        wrapper = ttk.Frame(self.auth_frame)
        wrapper.place(relx=0.5, rely=0.46, anchor="center")

        ttk.Label(wrapper, text="HỆ THỐNG ĐẤU GIÁ TRỰC TUYẾN", style="Title.TLabel").grid(
            row=0, column=0, columnspan=3, pady=(0, 6)
        )
        ttk.Label(wrapper, text="Kết nối TCP thời gian thực • IT4062").grid(
            row=1, column=0, columnspan=3, pady=(0, 18)
        )

        conn_box = ttk.LabelFrame(wrapper, text="Cấu hình kết nối Server", padding=12)
        conn_box.grid(row=2, column=0, columnspan=3, sticky="ew", pady=(0, 14))

        ttk.Label(conn_box, text="Host:").grid(row=0, column=0, sticky="w", padx=(0, 6))
        ttk.Entry(conn_box, textvariable=self.host_var, width=18).grid(row=0, column=1, padx=(0, 12))
        ttk.Label(conn_box, text="Port:").grid(row=0, column=2, sticky="w", padx=(0, 6))
        ttk.Entry(conn_box, textvariable=self.port_var, width=8).grid(row=0, column=3, padx=(0, 12))
        self.conn_btn = ttk.Button(conn_box, text="Kết nối", command=self._toggle_connection)
        self.conn_btn.grid(row=0, column=4)

        ttk.Label(conn_box, textvariable=self.conn_status_var, foreground="#37474f").grid(
            row=1, column=0, columnspan=5, sticky="w", pady=(8, 0)
        )

        auth_box = ttk.LabelFrame(wrapper, text="Đăng nhập / Đăng ký tài khoản", padding=16)
        auth_box.grid(row=3, column=0, columnspan=3, sticky="ew")

        ttk.Label(auth_box, text="Tên đăng nhập:").grid(row=0, column=0, sticky="w", pady=6)
        self.username_entry = ttk.Entry(auth_box, textvariable=self.username_var, width=28)
        self.username_entry.grid(row=0, column=1, columnspan=2, sticky="ew", padx=(10, 0), pady=6)

        ttk.Label(auth_box, text="Mật khẩu:").grid(row=1, column=0, sticky="w", pady=6)
        self.password_entry = ttk.Entry(auth_box, textvariable=self.password_var, show="*", width=28)
        self.password_entry.grid(row=1, column=1, columnspan=2, sticky="ew", padx=(10, 0), pady=6)
        self.password_entry.bind("<Return>", lambda _e: self._on_login())

        btn_row = ttk.Frame(auth_box)
        btn_row.grid(row=2, column=0, columnspan=3, pady=(14, 2))
        ttk.Button(btn_row, text="Đăng nhập", width=16, command=self._on_login).pack(side="left", padx=6)
        ttk.Button(btn_row, text="Đăng ký", width=16, command=self._on_register).pack(side="left", padx=6)

    def _build_lobby_frame(self) -> None:
        self.lobby_frame = ttk.Frame(self.root, padding=14)

        top = ttk.Frame(self.lobby_frame)
        top.pack(fill="x", pady=(0, 10))
        ttk.Label(top, text="SẢNH PHÒNG ĐẤU GIÁ", style="Title.TLabel").pack(side="left")
        ttk.Button(top, text="Đăng xuất", command=self._on_logout).pack(side="right", padx=(6, 0))
        ttk.Button(top, text="Làm mới", command=self._on_refresh_rooms).pack(side="right", padx=6)
        ttk.Label(top, textvariable=self.lobby_user_var, style="Header.TLabel").pack(side="right", padx=12)

        list_box = ttk.LabelFrame(self.lobby_frame, text="Danh sách phòng đang hoạt động", padding=8)
        list_box.pack(fill="both", expand=True, pady=(0, 10))

        columns = ("room_id", "name", "owner", "members")
        self.rooms_tree = ttk.Treeview(list_box, columns=columns, show="headings", selectmode="browse")
        self.rooms_tree.heading("room_id", text="ID")
        self.rooms_tree.heading("name", text="Tên phòng")
        self.rooms_tree.heading("owner", text="Chủ phòng")
        self.rooms_tree.heading("members", text="Số người")

        self.rooms_tree.column("room_id", width=70, anchor="center")
        self.rooms_tree.column("name", width=420, anchor="w")
        self.rooms_tree.column("owner", width=200, anchor="center")
        self.rooms_tree.column("members", width=110, anchor="center")

        rooms_scroll = ttk.Scrollbar(list_box, orient="vertical", command=self.rooms_tree.yview)
        self.rooms_tree.configure(yscrollcommand=rooms_scroll.set)
        self.rooms_tree.pack(side="left", fill="both", expand=True)
        rooms_scroll.pack(side="right", fill="y")
        self.rooms_tree.bind("<Double-1>", lambda _e: self._on_join_room())

        action_box = ttk.LabelFrame(self.lobby_frame, text="Tạo hoặc tham gia phòng", padding=10)
        action_box.pack(fill="x")

        ttk.Label(action_box, text="Tên phòng mới:").pack(side="left", padx=(0, 6))
        room_entry = ttk.Entry(action_box, textvariable=self.new_room_name_var, width=32)
        room_entry.pack(side="left", padx=(0, 8))
        room_entry.bind("<Return>", lambda _e: self._on_create_room())
        ttk.Button(action_box, text="Tạo phòng", command=self._on_create_room).pack(side="left", padx=(0, 20))
        ttk.Button(action_box, text="Vào phòng đã chọn", command=self._on_join_room).pack(side="right")

    def _build_room_frame(self) -> None:
        self.room_frame = ttk.Frame(self.root, padding=10)

        top = ttk.Frame(self.room_frame)
        top.pack(fill="x", pady=(0, 8))
        ttk.Label(top, textvariable=self.room_header_var, style="Header.TLabel").pack(side="left")
        ttk.Label(top, textvariable=self.room_role_var, style="Role.TLabel").pack(side="left", padx=12)
        ttk.Button(top, text="Rời phòng", command=self._on_leave_room).pack(side="right", padx=(6, 0))
        ttk.Button(top, text="Làm mới", command=self._on_refresh_items).pack(side="right", padx=6)

        live_box = ttk.LabelFrame(self.room_frame, text="Phiên đấu giá trực tiếp", padding=10)
        live_box.pack(fill="x", pady=(0, 8))

        info_row = ttk.Frame(live_box)
        info_row.pack(fill="x")
        left_info = ttk.Frame(info_row)
        left_info.pack(side="left", fill="x", expand=True)
        ttk.Label(left_info, textvariable=self.active_title_var, font=("TkDefaultFont", 13, "bold")).pack(anchor="w")
        ttk.Label(left_info, textvariable=self.active_desc_var, wraplength=400, foreground="#546e7a").pack(anchor="w", pady=(2, 0))

        ttk.Label(left_info, textvariable=self.clock_var, foreground="#155e75",
                  font=("TkDefaultFont", 12, "bold")).pack(anchor="w")
        price_info = ttk.Frame(info_row)
        price_info.pack(side="right", padx=(10, 0))
        ttk.Label(price_info, textvariable=self.active_price_var, style="Price.TLabel").pack(anchor="e")
        ttk.Label(price_info, textvariable=self.active_leader_var, font=("TkDefaultFont", 10, "bold")).pack(anchor="e")

        meta_row = ttk.Frame(live_box)
        meta_row.pack(fill="x", pady=(6, 6))
        ttk.Label(meta_row, textvariable=self.active_start_var).pack(side="left", padx=(0, 20))
        ttk.Label(meta_row, textvariable=self.active_buy_now_var).pack(side="left")

        self.warning_label = tk.Label(
            live_box,
            text="Chưa bắt đầu phiên đấu giá",
            bg="#eceff1",
            fg="#37474f",
            font=("TkDefaultFont", 10, "bold"),
            padx=10,
            pady=6,
            relief="groove",
        )
        self.warning_label.pack(fill="x", pady=(0, 8))

        bid_row = ttk.Frame(live_box)
        bid_row.pack(fill="x")

        self.quick_bid_btn = ttk.Button(
            bid_row,
            text="Tố nhanh (+10.000đ)",
            command=self._on_quick_bid,
            state="disabled",
        )
        self.quick_bid_btn.pack(side="left", padx=(0, 14))

        ttk.Label(bid_row, text="Giá tự chọn (VND):").pack(side="left", padx=(0, 6))
        self.custom_bid_entry = ttk.Entry(bid_row, textvariable=self.custom_bid_var, width=16)
        self.custom_bid_entry.pack(side="left", padx=(0, 6))
        self.custom_bid_entry.bind("<Return>", lambda _e: self._on_custom_bid())

        self.custom_bid_btn = ttk.Button(
            bid_row,
            text="Đặt giá",
            command=self._on_custom_bid,
            state="disabled",
        )
        self.custom_bid_btn.pack(side="left", padx=(0, 14))

        self.buy_now_btn = ttk.Button(
            bid_row,
            text="Mua ngay",
            command=self._on_buy_now,
            state="disabled",
        )
        self.buy_now_btn.pack(side="right")

        items_box = ttk.LabelFrame(self.room_frame, text="Danh sách vật phẩm trong phòng", padding=6)
        items_box.pack(fill="both", expand=True, pady=(0, 8))

        item_cols = ("item_id", "name", "start", "current", "buy_now", "status", "leader")
        self.items_tree = ttk.Treeview(items_box, columns=item_cols, show="headings", height=7, selectmode="browse")
        self.items_tree.heading("item_id", text="ID")
        self.items_tree.heading("name", text="Tên vật phẩm")
        self.items_tree.heading("start", text="Khởi điểm")
        self.items_tree.heading("current", text="Giá hiện tại")
        self.items_tree.heading("buy_now", text="Mua ngay")
        self.items_tree.heading("status", text="Trạng thái")
        self.items_tree.heading("leader", text="Người dẫn đầu")

        self.items_tree.column("item_id", width=55, anchor="center")
        self.items_tree.column("name", width=220, anchor="w")
        self.items_tree.column("start", width=120, anchor="e")
        self.items_tree.column("current", width=125, anchor="e")
        self.items_tree.column("buy_now", width=120, anchor="e")
        self.items_tree.column("status", width=100, anchor="center")
        self.items_tree.column("leader", width=140, anchor="center")

        self.items_tree.tag_configure("ACTIVE", background="#e8f5e9", foreground="#1b5e20")
        self.items_tree.tag_configure("UNSOLD", foreground="#b45309")
        self.items_tree.tag_configure("SOLD", foreground="#757575")
        self.items_tree.tag_configure("PENDING", foreground="#212121")

        items_scroll = ttk.Scrollbar(items_box, orient="vertical", command=self.items_tree.yview)
        self.items_tree.configure(yscrollcommand=items_scroll.set)
        self.items_tree.pack(side="left", fill="both", expand=True)
        items_scroll.pack(side="right", fill="y")

        owner_box = ttk.LabelFrame(self.room_frame, text="Quản lý vật phẩm (chỉ dành cho Chủ phòng)", padding=8)
        owner_box.pack(fill="x", pady=(0, 8))

        ttk.Label(owner_box, text="Tên:").grid(row=0, column=0, sticky="w", padx=(0, 4))
        self.item_name_entry = ttk.Entry(owner_box, textvariable=self.item_name_var, width=18)
        self.item_name_entry.grid(row=0, column=1, padx=(0, 10))

        ttk.Label(owner_box, text="Khởi điểm:").grid(row=0, column=2, sticky="w", padx=(0, 4))
        self.item_start_entry = ttk.Entry(owner_box, textvariable=self.item_start_var, width=12)
        self.item_start_entry.grid(row=0, column=3, padx=(0, 10))

        ttk.Label(owner_box, text="Mua ngay:").grid(row=0, column=4, sticky="w", padx=(0, 4))
        self.item_buy_now_entry = ttk.Entry(owner_box, textvariable=self.item_buy_now_var, width=12)
        self.item_buy_now_entry.grid(row=0, column=5, padx=(0, 10))

        ttk.Label(owner_box, text="Mô tả:").grid(row=0, column=6, sticky="w", padx=(0, 4))
        self.item_desc_entry = ttk.Entry(owner_box, textvariable=self.item_desc_var, width=20)
        self.item_desc_entry.grid(row=0, column=7, padx=(0, 10), sticky="ew")
        owner_box.columnconfigure(7, weight=1)

        owner_btns = ttk.Frame(owner_box)
        owner_btns.grid(row=1, column=0, columnspan=8, sticky="w", pady=(8, 0))
        self.add_item_btn = ttk.Button(owner_btns, text="Thêm vật phẩm", command=self._on_add_item)
        self.add_item_btn.pack(side="left", padx=(0, 8))
        self.del_item_btn = ttk.Button(owner_btns, text="Xóa vật phẩm chờ (PENDING)", command=self._on_del_item)
        self.del_item_btn.pack(side="left", padx=(0, 8))
        self.start_auction_btn = ttk.Button(owner_btns, text="Bắt đầu phiên đấu giá", command=self._on_start_auction)
        self.start_auction_btn.pack(side="left")

        log_box = ttk.LabelFrame(self.room_frame, text="Nhật ký sự kiện thời gian thực", padding=6)
        log_box.pack(fill="both", expand=False)

        self.log_text = tk.Text(log_box, height=7, state="disabled", wrap="word")
        log_scroll = ttk.Scrollbar(log_box, orient="vertical", command=self.log_text.yview)
        self.log_text.configure(yscrollcommand=log_scroll.set)
        self.log_text.pack(side="left", fill="both", expand=True)
        log_scroll.pack(side="right", fill="y")

    def _build_status_bar(self) -> None:
        bar = ttk.Label(self.root, textvariable=self.status_bar_var, relief="sunken", anchor="w", padding=(8, 3))
        bar.pack(side="bottom", fill="x")

    def _show_frame(self, name: str) -> None:
        self.auth_frame.pack_forget()
        self.lobby_frame.pack_forget()
        self.room_frame.pack_forget()
        if name == "auth":
            self.auth_frame.pack(fill="both", expand=True)
        elif name == "lobby":
            self.lobby_frame.pack(fill="both", expand=True)
        elif name == "room":
            self.room_frame.pack(fill="both", expand=True)

    def _set_status(self, text: str) -> None:
        self.status_bar_var.set(text)

    def _append_log(self, text: str) -> None:
        timestamp = datetime.now().strftime("%H:%M:%S")
        self.log_text.configure(state="normal")
        self.log_text.insert("end", f"[{timestamp}] {text}\n")
        self.log_text.see("end")
        self.log_text.configure(state="disabled")

    def _clear_log(self) -> None:
        self.log_text.configure(state="normal")
        self.log_text.delete("1.0", "end")
        self.log_text.configure(state="disabled")

    def _set_warning_banner(self, text: str, bg: str, fg: str) -> None:
        self.warning_label.configure(text=text, bg=bg, fg=fg)

    def _is_owner(self) -> bool:
        return bool(self.username and self.current_room_owner and self.username == self.current_room_owner)

    def _update_role_controls(self) -> None:
        is_owner = self._is_owner()
        self.room_role_var.set("[Chủ phòng]" if is_owner else "[Người tham gia]")

        owner_state = "normal" if is_owner else "disabled"
        self.item_name_entry.configure(state=owner_state)
        self.item_start_entry.configure(state=owner_state)
        self.item_buy_now_entry.configure(state=owner_state)
        self.item_desc_entry.configure(state=owner_state)
        self.add_item_btn.configure(state=owner_state)
        self.del_item_btn.configure(state=owner_state)
        self.start_auction_btn.configure(state=owner_state)

        can_bid = (not is_owner) and (self.active_item_id is not None)
        self.buy_now_btn.configure(state="normal" if can_bid else "disabled")
        item = self.items_by_id.get(self.active_item_id)
        can_bid = (can_bid and item and item["leader"] != self.username and
                   item["current_price"] + MIN_BID_INCREMENT < item["buy_now_price"])
        bid_state = "normal" if can_bid else "disabled"
        self.quick_bid_btn.configure(state=bid_state)
        self.custom_bid_btn.configure(state=bid_state)

    def _update_live_panel(self) -> None:
        if self.active_item_id is None or self.active_item_id not in self.items_by_id:
            self.active_title_var.set("Chưa có vật phẩm nào đang đấu giá")
            self.deadline = None
            self.clock_var.set("")
            self.active_desc_var.set("")
            self.active_start_var.set("Khởi điểm: -")
            self.active_price_var.set("Giá hiện tại: -")
            self.active_buy_now_var.set("Mua ngay: -")
            self.active_leader_var.set("Người dẫn đầu: -")
            self.quick_bid_btn.configure(text="Tố nhanh (+10.000đ)")
            self.buy_now_btn.configure(text="Mua ngay")
            self._update_role_controls()
            return

        item = self.items_by_id[self.active_item_id]
        current_price = int(item["current_price"])
        start_price = int(item["start_price"])
        buy_now_price = int(item["buy_now_price"])
        leader = str(item["leader"])
        leader_display = "Chưa có" if leader in ("", "NONE") else leader

        self.active_title_var.set(f"#{item['item_id']} - {item['name']}")
        desc = str(item.get("desc", ""))
        self.active_desc_var.set(desc if desc else "Đang nhận lượt trả giá trực tiếp")
        self.active_start_var.set(f"Khởi điểm: {format_vnd(start_price)}")
        self.active_price_var.set(f"Giá hiện tại: {format_vnd(current_price)}")
        self.active_buy_now_var.set(f"Mua ngay: {format_vnd(buy_now_price)}")
        self.active_leader_var.set(f"Người dẫn đầu: {leader_display}")

        next_min_bid = current_price + MIN_BID_INCREMENT
        self.quick_bid_btn.configure(text=f"Tố nhanh (+10.000đ → {format_vnd(next_min_bid)})")
        self.buy_now_btn.configure(text=f"Mua ngay ({format_vnd(buy_now_price)})")
        self._update_role_controls()

    def _connect_if_needed(self) -> bool:
        if self.client.is_connected:
            return True
        host = self.host_var.get().strip()
        port_raw = self.port_var.get().strip()
        if not host or not port_raw.isdigit():
            messagebox.showerror("Lỗi cấu hình", "Vui lòng nhập Host và Port hợp lệ.")
            return False
        port = int(port_raw)
        if not (1 <= port <= 65535):
            messagebox.showerror("Lỗi cấu hình", "Port phải nằm trong khoảng 1–65535.")
            return False
        try:
            self.client.connect(host, port)
        except OSError as exc:
            self.conn_status_var.set(f"Kết nối thất bại: {exc}")
            messagebox.showerror("Không thể kết nối", f"Không kết nối được tới {host}:{port}\n{exc}")
            return False
        self.conn_status_var.set(f"Đã kết nối tới {host}:{port}")
        self.conn_btn.configure(text="Ngắt kết nối")
        self._set_status(f"Đã kết nối {host}:{port}")
        return True

    def _toggle_connection(self) -> None:
        if self.client.is_connected:
            self.client.disconnect(send_quit=True)
            self.username = None
            self._reset_room_state()
            self.conn_status_var.set("Đã ngắt kết nối")
            self.conn_btn.configure(text="Kết nối")
            self._set_status("Đã ngắt kết nối khỏi Server")
        else:
            self._connect_if_needed()

    def _safe_send(self, action) -> None:
        try:
            action()
        except (OSError, ValueError) as exc:
            messagebox.showerror("Lỗi gửi lệnh", str(exc))

    def _on_register(self) -> None:
        user = self.username_var.get().strip()
        pw = self.password_var.get()
        if not user or not pw:
            messagebox.showwarning("Thiếu thông tin", "Vui lòng nhập đầy đủ tên đăng nhập và mật khẩu.")
            return
        if any(c in user or c in pw for c in ("|", " ", "\t", "\r", "\n")):
            messagebox.showwarning("Ký tự không hợp lệ", "Tài khoản và mật khẩu không được chứa khoảng trắng hoặc '|'.")
            return
        if not self._connect_if_needed():
            return
        self._safe_send(lambda: self.client.register(user, pw))

    def _on_login(self) -> None:
        user = self.username_var.get().strip()
        pw = self.password_var.get()
        if not user or not pw:
            messagebox.showwarning("Thiếu thông tin", "Vui lòng nhập đầy đủ tên đăng nhập và mật khẩu.")
            return
        if not self._connect_if_needed():
            return
        self._safe_send(lambda: self.client.login(user, pw))

    def _on_logout(self) -> None:
        if self.client.is_connected:
            self._safe_send(self.client.logout)

    def _on_refresh_rooms(self) -> None:
        if self.client.is_connected:
            self._last_list_kind = "rooms"
            self._safe_send(self.client.list_rooms)

    def _on_create_room(self) -> None:
        name = self.new_room_name_var.get().strip()
        if not name:
            messagebox.showwarning("Thiếu thông tin", "Vui lòng nhập tên phòng.")
            return
        if any(c in name for c in ("|", ":", ";", "\r", "\n")):
            messagebox.showwarning("Ký tự không hợp lệ", "Tên phòng không được chứa '|', ':' hoặc ';'.")
            return
        self._safe_send(lambda: self.client.create_room(name))

    def _on_join_room(self) -> None:
        selected = self.rooms_tree.selection()
        if not selected:
            messagebox.showinfo("Chưa chọn phòng", "Hãy chọn một phòng trong danh sách.")
            return
        values = self.rooms_tree.item(selected[0], "values")
        room_id = int(values[0])
        self._pending_room = {
            "room_id": str(room_id),
            "name": str(values[1]),
            "owner": str(values[2]),
        }
        self._safe_send(lambda: self.client.join_room(room_id))

    def _on_leave_room(self) -> None:
        if self.client.is_connected and self.current_room_id is not None:
            self._safe_send(self.client.leave_room)

    def _on_refresh_items(self) -> None:
        if self.client.is_connected and self.current_room_id is not None:
            self._last_list_kind = "items"
            self._safe_send(lambda: self.client.list_items(self.current_room_id))

    def _on_add_item(self) -> None:
        if self.current_room_id is None:
            return
        name = self.item_name_var.get().strip()
        desc = self.item_desc_var.get().strip()
        start_price = parse_price(self.item_start_var.get())
        buy_now_price = parse_price(self.item_buy_now_var.get())

        if not name:
            messagebox.showwarning("Thiếu thông tin", "Vui lòng nhập tên vật phẩm.")
            return
        if ":" in name or any(c in name or c in desc for c in ("|", ";", "\r", "\n")):
            messagebox.showwarning("Ký tự không hợp lệ", "Tên và mô tả không được chứa '|' hoặc ';'. Tên cũng không được chứa ':'.")
            return
        if start_price is None or buy_now_price is None:
            messagebox.showwarning("Giá không hợp lệ", "Giá khởi điểm và giá mua ngay phải là số nguyên dương.")
            return
        if buy_now_price <= start_price:
            messagebox.showwarning("Giá không hợp lệ", "Giá mua ngay phải lớn hơn giá khởi điểm.")
            return

        rid = self.current_room_id
        self._safe_send(lambda: self.client.add_item(rid, name, start_price, buy_now_price, desc))

    def _on_del_item(self) -> None:
        if self.current_room_id is None:
            return
        selected = self.items_tree.selection()
        if not selected:
            messagebox.showinfo("Chưa chọn vật phẩm", "Hãy chọn vật phẩm cần xóa trong bảng.")
            return
        values = self.items_tree.item(selected[0], "values")
        item_id = int(values[0])
        status = str(values[5])
        if status != "PENDING":
            messagebox.showwarning("Không thể xóa", "Chỉ được xóa vật phẩm ở trạng thái PENDING.")
            return
        rid = self.current_room_id
        self._safe_send(lambda: self.client.del_item(rid, item_id))

    def _on_start_auction(self) -> None:
        if self.current_room_id is None:
            return
        rid = self.current_room_id
        self._safe_send(lambda: self.client.start_auction(rid))

    def _on_quick_bid(self) -> None:
        if self.current_room_id is None or self.active_item_id is None:
            return
        item = self.items_by_id.get(self.active_item_id)
        if not item:
            return
        amount = int(item["current_price"]) + MIN_BID_INCREMENT
        rid = self.current_room_id
        iid = self.active_item_id
        self._safe_send(lambda: self.client.bid(rid, iid, amount))

    def _on_custom_bid(self) -> None:
        if self.current_room_id is None or self.active_item_id is None:
            return
        amount = parse_price(self.custom_bid_var.get())
        if amount is None:
            messagebox.showwarning("Giá không hợp lệ", "Vui lòng nhập số tiền hợp lệ.")
            return
        item = self.items_by_id.get(self.active_item_id)
        if item and amount >= int(item["buy_now_price"]):
            messagebox.showwarning("Giá đạt mức mua ngay", "Hãy chọn Mua ngay để chốt giao dịch.")
            return
        if item and amount < int(item["current_price"]) + MIN_BID_INCREMENT:
            min_required = int(item["current_price"]) + MIN_BID_INCREMENT
            messagebox.showwarning(
                "Giá quá thấp",
                f"Mức giá tối thiểu tiếp theo là {format_vnd(min_required)}.",
            )
            return
        rid = self.current_room_id
        iid = self.active_item_id
        self._safe_send(lambda: self.client.bid(rid, iid, amount))

    def _on_buy_now(self) -> None:
        if self.current_room_id is None or self.active_item_id is None:
            return
        item = self.items_by_id.get(self.active_item_id)
        if not item:
            return
        buy_price = int(item["buy_now_price"])
        rid, iid = self.current_room_id, self.active_item_id
        confirmed = messagebox.askyesno(
            "Xác nhận mua ngay",
            f"Chốt mua ngay vật phẩm #{item['item_id']} ({item['name']}) với giá {format_vnd(buy_price)}?",
        )
        if not confirmed or (rid, iid) != (self.current_room_id, self.active_item_id):
            return
        self._safe_send(lambda: self.client.buy_now(rid, iid))

    def _reset_room_state(self) -> None:
        self.current_room_id = None
        self.current_room_name = ""
        self.current_room_owner = ""
        self._pending_room = None
        self.items_by_id.clear()
        self.active_item_id = None
        for row in self.items_tree.get_children():
            self.items_tree.delete(row)
        self._clear_log()
        self._set_warning_banner("Chưa bắt đầu phiên đấu giá", "#eceff1", "#37474f")
        self._update_live_panel()

    def _populate_rooms(self, payload: str) -> None:
        self.rooms_by_id.clear()
        for row in self.rooms_tree.get_children():
            self.rooms_tree.delete(row)
        if payload == "EMPTY" or not payload:
            return
        for entry in payload.split(";"):
            parts = entry.split(":")
            if len(parts) < 4:
                continue
            rid = int(parts[0])
            self.rooms_by_id[rid] = {
                "room_id": parts[0],
                "name": parts[1],
                "owner": parts[2],
                "members": parts[3],
            }
            self.rooms_tree.insert("", "end", iid=str(rid), values=(parts[0], parts[1], parts[2], parts[3]))

    def _populate_items(self, payload: str) -> None:
        prev_active_id = self.active_item_id
        prev_descs = {iid: str(data.get("desc", "")) for iid, data in self.items_by_id.items()}
        self.items_by_id.clear()
        self.active_item_id = None

        for row in self.items_tree.get_children():
            self.items_tree.delete(row)

        if payload and payload != "EMPTY":
            for entry in payload.split(";"):
                parts = entry.split(":")
                if len(parts) < 7:
                    continue
                item_id = int(parts[0])
                start_p = int(parts[2])
                curr_p = int(parts[3])
                buy_p = int(parts[4])
                status = parts[5]
                leader = parts[6]

                self.items_by_id[item_id] = {
                    "item_id": item_id,
                    "name": parts[1],
                    "start_price": start_p,
                    "current_price": curr_p,
                    "buy_now_price": buy_p,
                    "status": status,
                    "leader": leader,
                    "desc": prev_descs.get(item_id, ""),
                }
                if status == "ACTIVE":
                    self.active_item_id = item_id

                leader_text = "-" if leader in ("", "NONE") else leader
                self.items_tree.insert(
                    "",
                    "end",
                    iid=str(item_id),
                    values=(
                        item_id,
                        parts[1],
                        format_vnd(start_p),
                        format_vnd(curr_p),
                        format_vnd(buy_p),
                        status,
                        leader_text,
                    ),
                    tags=(status,),
                )

        if self.active_item_id is not None and self.active_item_id != prev_active_id:
            self._set_warning_banner("Đang đấu giá — sẵn sàng nhận lượt trả giá", "#e8f5e9", "#1b5e20")
        elif self.active_item_id is None and prev_active_id is None:
            self._set_warning_banner("Chưa có vật phẩm đang đấu giá", "#eceff1", "#37474f")

        self._update_live_panel()
        self._sync_active_item()

    def _sync_active_item(self) -> None:
        rid, iid = self.current_room_id, self.active_item_id
        if rid is not None and iid is not None:
            self._safe_send(lambda: self.client.get_item(rid, iid, with_time=True))

    def _poll_messages(self) -> None:
        for msg in self.client.drain_messages():
            self._handle_message(msg)
        if self.deadline is not None:
            seconds = max(0, ceil(self.deadline - monotonic()))
            self.clock_var.set(f"Dự kiến chốt sau {seconds // 60:02d}:{seconds % 60:02d}"
                               if seconds else "Đang chờ máy chủ chốt phiên")
        self._poll_job = self.root.after(POLL_INTERVAL_MS, self._poll_messages)

    def _handle_message(self, msg: ServerMessage) -> None:
        if msg.kind == "OK":
            self._handle_ok(msg)
        elif msg.kind == "ERR":
            self._handle_err(msg)
        elif msg.kind == "NOTIFY":
            self._handle_notify(msg)
        elif msg.kind == "DISCONNECTED":
            reason = msg.fields[1] if len(msg.fields) >= 2 else "UNKNOWN"
            self._handle_disconnect(reason)

    def _handle_ok(self, msg: ServerMessage) -> None:
        f = msg.fields
        if len(f) == 12:  # GET_ITEM with TIME
            iid = int(f[2])
            item = self.items_by_id.get(iid)
            if iid == self.active_item_id and item and f[7] == "ACTIVE" and int(f[5]) == item["current_price"]:
                item["desc"] = f[9]
                self.deadline = monotonic() + int(f[10])
                self._update_live_panel()
                if int(f[11]):
                    self._show_warning(int(f[11]), iid, int(f[5]), f[8])
            return
        text = msg.message_text
        if text.startswith("Connected"):
            self.conn_status_var.set("Đã kết nối tới Server")
            self.conn_btn.configure(text="Ngắt kết nối")
            self._set_status(text)
            return

        if msg.status_code == 201 and text.startswith("Registered user "):
            self._set_status(text)
            messagebox.showinfo("Đăng ký thành công", f"{text}\nBạn có thể nhấn Đăng nhập ngay.")
            return

        if text.startswith("Welcome "):
            self.username = text.split("Welcome ", 1)[1].strip()
            self.lobby_user_var.set(f"Xin chào: {self.username}")
            self.password_var.set("")
            self._show_frame("lobby")
            self._set_status(f"Đã đăng nhập với tài khoản {self.username}")
            self._on_refresh_rooms()
            return

        if text == "Logged out":
            self.username = None
            self._reset_room_state()
            self._show_frame("auth")
            self._set_status("Đã đăng xuất")
            return

        if msg.status_code == 201 and len(msg.fields) >= 4 and msg.fields[3].startswith("Room created:"):
            self.new_room_name_var.set("")
            self._set_status(f"Đã tạo phòng #{msg.fields[2]}")
            self._on_refresh_rooms()
            return

        if text.startswith("Joined room "):
            rid = int(text.split("Joined room ", 1)[1].strip())
            info = self._pending_room or self.rooms_by_id.get(rid, {})
            self.current_room_id = rid
            self.current_room_name = info.get("name", f"Phòng #{rid}")
            self.current_room_owner = info.get("owner", "")
            self._pending_room = None
            self.room_header_var.set(f"PHÒNG #{rid}: {self.current_room_name} (Chủ phòng: {self.current_room_owner})")
            self._clear_log()
            self._append_log(f"Bạn đã tham gia phòng #{rid} ({self.current_room_name}).")
            self._show_frame("room")
            self._update_role_controls()
            self._set_status(f"Đang ở trong phòng #{rid}")
            self._on_refresh_items()
            return

        if text.startswith("Left room "):
            self._reset_room_state()
            self._show_frame("lobby")
            self._set_status(text)
            self._on_refresh_rooms()
            return

        if msg.status_code == 201 and len(msg.fields) >= 4 and msg.fields[3].startswith("Item added:"):
            self.item_name_var.set("")
            self.item_start_var.set("")
            self.item_buy_now_var.set("")
            self.item_desc_var.set("")
            self._append_log(f"[THÀNH CÔNG] Đã thêm vật phẩm #{msg.fields[2]}.")
            self._set_status(f"Đã thêm vật phẩm #{msg.fields[2]}")
            self._on_refresh_items()
            return

        if text.startswith("Item ") and text.endswith(" deleted"):
            self._append_log(f"[THÀNH CÔNG] {text}")
            self._set_status(text)
            self._on_refresh_items()
            return

        if len(msg.fields) >= 4 and msg.fields[3].startswith("Auction started:"):
            self._append_log(f"[BẮT ĐẦU] Đã kích hoạt vật phẩm #{msg.fields[2]} lên sàn.")
            self._set_status(f"Phiên đấu giá đã bắt đầu (#{msg.fields[2]})")
            self._on_refresh_items()
            return

        if len(msg.fields) >= 5 and msg.fields[4] == "Bid accepted":
            self.custom_bid_var.set("")
            self._set_status(f"Đặt giá thành công: {format_vnd(int(msg.fields[3]))}")
            return

        if len(msg.fields) >= 5 and msg.fields[4] == "Bought now successfully":
            self._set_status(f"Mua ngay thành công vật phẩm #{msg.fields[2]}")
            return

        if len(msg.fields) == 3:
            if text == "EMPTY":
                if self.current_room_id is not None and self._last_list_kind == "items":
                    self._populate_items("EMPTY")
                else:
                    self._populate_rooms("EMPTY")
                return
            if ":" in text:
                first_parts = text.split(";")[0].split(":")
                if len(first_parts) >= 7:
                    self._populate_items(text)
                    return
                if len(first_parts) >= 4:
                    self._populate_rooms(text)
                    return

        self._set_status(text)

    def _handle_err(self, msg: ServerMessage) -> None:
        code = msg.status_code if msg.status_code is not None else "?"
        text = msg.message_text
        self._set_status(f"Lỗi {code}: {text}")
        if self.current_room_id is not None:
            self._append_log(f"[LỖI {code}] {text}")
        messagebox.showerror(f"Lỗi ({code})", text)

    def _handle_notify(self, msg: ServerMessage) -> None:
        event = msg.event
        fields = msg.fields

        if event == "USER_JOINED" and len(fields) >= 3:
            self._append_log(f"[PHÒNG] '{fields[2]}' đã tham gia phòng.")
            return

        if event == "USER_LEFT" and len(fields) >= 3:
            self._append_log(f"[PHÒNG] '{fields[2]}' đã rời phòng.")
            return

        if event == "NEW_ITEM" and len(fields) >= 6:
            item_id = int(fields[2])
            name = fields[3]
            start_p = format_vnd(int(fields[4]))
            buy_p = format_vnd(int(fields[5]))
            desc = fields[6] if len(fields) >= 7 and fields[6] else ""
            if item_id in self.items_by_id and desc:
                self.items_by_id[item_id]["desc"] = desc
            self._append_log(f"[SÀN ĐẤU GIÁ] #{item_id} {name} | Khởi điểm: {start_p} | Mua ngay: {buy_p}")
            self._on_refresh_items()
            return

        if event == "NEW_BID" and len(fields) >= 5:
            item_id = int(fields[2])
            bidder = fields[3]
            price = int(fields[4])
            self._append_log(f"[GIÁ MỚI] Vật phẩm #{item_id}: {bidder} trả {format_vnd(price)}")
            if item_id in self.items_by_id:
                item = self.items_by_id[item_id]
                item["current_price"] = price
                item["leader"] = bidder
                item["status"] = "ACTIVE"
                self.active_item_id = item_id
                if self.items_tree.exists(str(item_id)):
                    self.items_tree.item(
                        str(item_id),
                        values=(
                            item_id,
                            item["name"],
                            format_vnd(int(item["start_price"])),
                            format_vnd(price),
                            format_vnd(int(item["buy_now_price"])),
                            "ACTIVE",
                            bidder,
                        ),
                        tags=("ACTIVE",),
                    )
                self._update_live_panel()
            else:
                self._on_refresh_items()
            self._set_warning_banner(
                f"Có lượt tố mới từ {bidder} ({format_vnd(price)}) — đã đặt lại bộ đếm!",
                "#e8f5e9",
                "#1b5e20",
            )
            self._sync_active_item()
            self._set_status(f"Giá mới #{item_id}: {format_vnd(price)} ({bidder})")
            return

        if event == "COUNTDOWN" and len(fields) >= 6:
            attempt = int(fields[2])
            item_id = int(fields[3])
            price = int(fields[4])
            leader = fields[5]
            self._append_log(f"[CẢNH BÁO {attempt}/3] #{item_id} • {format_vnd(price)}")
            self._show_warning(attempt, item_id, price, leader)
            self._sync_active_item()
            return

        if event == "ITEM_UNSOLD" and len(fields) >= 3:
            text = f"Vật phẩm #{fields[2]} hết giờ, không có người trả giá."
            self._append_log(text)
            self._set_warning_banner(text, "#fff7ed", "#9a3412")
            self._set_status(text)
            self._on_refresh_items()
            return

        if event == "ITEM_SOLD" and len(fields) >= 6:
            item_id = int(fields[2])
            winner = fields[3]
            price = int(fields[4])
            reason = fields[5]
            winner_text = "Không có người mua" if winner == "NONE" else winner
            reason_text = "MUA NGAY" if reason == "BUY_NOW" else "HẾT GIỜ"

            self._set_warning_banner(
                f"ĐÃ CHỐT ĐƠN #{item_id}: {winner_text} — {format_vnd(price)} ({reason_text})",
                "#e3f2fd",
                "#0d47a1",
            )
            self._append_log(f"[CHỐT ĐƠN] #{item_id} thuộc về {winner_text} với giá {format_vnd(price)} ({reason_text}).")
            self._set_status(f"Đã chốt đơn vật phẩm #{item_id}")
            self._on_refresh_items()

    def _show_warning(self, attempt, item_id, price, leader):
        leader_text = "Chưa có ai" if leader == "NONE" else leader

        palette = {
            1: ("#fff8e1", "#e65100"),
            2: ("#ffe0b2", "#bf360c"),
            3: ("#ffcdd2", "#b71c1c"),
        }
        bg, fg = palette.get(attempt, ("#ffe0b2", "#bf360c"))
        banner = f"CẢNH BÁO LẦN {attempt}/3 — Vật phẩm #{item_id} ({format_vnd(price)} • {leader_text}) sắp chốt đơn!"
        self._set_warning_banner(banner, bg, fg)

    def _handle_disconnect(self, reason: str) -> None:
        self.username = None
        self._reset_room_state()
        self.conn_status_var.set(f"Mất kết nối ({reason})")
        self.conn_btn.configure(text="Kết nối")
        self._show_frame("auth")
        self._set_status(f"Ngắt kết nối: {reason}")
        messagebox.showwarning("Mất kết nối", f"Kết nối tới Server đã đóng ({reason}).")

    def _on_close(self) -> None:
        if self._poll_job is not None:
            try:
                self.root.after_cancel(self._poll_job)
            except tk.TclError:
                pass
            self._poll_job = None
        try:
            self.client.disconnect(send_quit=True)
        except Exception:
            pass
        self.root.destroy()


def main() -> None:
    root = tk.Tk()
    AuctionApp(root)
    root.mainloop()


if __name__ == "__main__":
    main()