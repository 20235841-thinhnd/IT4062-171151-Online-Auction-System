"""Exercise two real Tk sessions. Use xvfb-run on a headless Linux worker."""
import sys
import time
import tkinter as tk
from pathlib import Path
from tkinter import messagebox
from unittest.mock import patch

from local_server import local_server

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "client_gui"))
from app import AuctionApp


def run():
    errors = []
    root = tk.Tk()
    root.withdraw()
    owner = AuctionApp(root)
    buyer = AuctionApp(tk.Toplevel(root))
    buyer.root.withdraw()
    root.report_callback_exception = lambda _, error, trace: errors.append(error)

    def wait(predicate, timeout=5):
        deadline = time.monotonic() + timeout
        while True:
            root.update()
            if errors:
                raise AssertionError(errors)
            if predicate():
                return
            if time.monotonic() > deadline:
                raise TimeoutError([app.status_bar_var.get() for app in (owner, buyer)])
            time.sleep(.02)

    def join(app):
        app._on_refresh_rooms()
        wait(lambda: 1 in app.rooms_by_id)
        app.rooms_tree.selection_set("1")
        app._on_join_room()
        wait(lambda: app.current_room_id == 1)

    def dialog(title, message):
        errors.append((title, message))

    with local_server() as (_, port), patch.object(messagebox, "showinfo"), \
            patch.object(messagebox, "showwarning", side_effect=dialog), \
            patch.object(messagebox, "showerror", side_effect=dialog), \
            patch.object(messagebox, "askyesno", return_value=True):
        try:
            for app, name in ((owner, "seller"), (buyer, "buyer")):
                app.port_var.set(str(port))
                app.username_var.set(name)
                app.password_var.set("demo")
                app._on_register()
                app._on_login()
                wait(lambda: app.username == name)
            owner.new_room_name_var.set("Market")
            owner._on_create_room()
            join(owner)
            for i in (1, 2):
                owner.item_name_var.set(f"Book{i}")
                owner.item_desc_var.set(f"Sách số {i}")
                owner.item_start_var.set("100000")
                owner.item_buy_now_var.set("500000")
                owner._on_add_item()
                wait(lambda: i in owner.items_by_id)
            owner._on_start_auction()
            wait(lambda: owner.active_item_id == 1)
            join(buyer)
            wait(lambda: buyer.active_item_id == 1)
            assert owner.quick_bid_btn.instate(["disabled"])
            assert buyer.add_item_btn.instate(["disabled"])
            buyer._on_quick_bid()
            apps = (owner, buyer)
            wait(lambda: all(app.items_by_id[1]["leader"] == "buyer" for app in apps))
            assert all(app.items_by_id[1]["current_price"] == 110000 for app in apps)
            buyer._on_buy_now()
            wait(lambda: all(app.active_item_id == 2 for app in apps))
            assert all(app.items_by_id[1]["status"] == "SOLD" for app in apps)
            buyer._on_leave_room()
            wait(lambda: buyer.current_room_id is None)
            assert not buyer.items_by_id
        finally:
            buyer._on_close()
            owner._on_close()
    print("Tk GUI OK: late join, permissions, bid, purchase, FIFO and leave")


if __name__ == "__main__":
    run()
