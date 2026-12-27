"""Local TCP contention test. Each round has exactly one legal winning price."""
import argparse
import socket
from concurrent.futures import ThreadPoolExecutor
from contextlib import ExitStack
from math import ceil
from threading import Barrier
from time import perf_counter

from local_server import local_server
from test_e2e_auction import AuctionTestClient


def request(client, command, expected="OK|200|"):
    client.send_cmd(command)
    return client.expect_response(expected)


def run(count, rounds):
    with local_server() as address, ExitStack() as stack:
        def connect(name, greeting="OK|200|"):
            c = AuctionTestClient(name, address)
            stack.callback(c.close)
            c.expect_response(greeting)
            return c

        bad = connect("long")
        bad.sock.sendall(b"x" * 1024)
        bad.expect_response("ERR|4002|")
        clients = []
        for i in range(count):
            c = connect(f"user{i}")
            clients.append(c)
            c.sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
            for fragment in (b"P", b"IN", b"G\r", b"\n"):
                c.sock.sendall(fragment)
            c.expect_response("OK|200|PONG")
            c.sock.sendall(b"PING\r\nLIST_ROOMS\r\n")
            c.expect_response("OK|200|PONG")
            c.expect_response("ERR|4010|")
            request(c, f"REGISTER|{c.name}|demo", "OK|201|")
            request(c, f"LOGIN|{c.name}|demo")
            if i == 0:
                request(c, "CREATE_ROOM|Load", "OK|201|1|")
                request(c, "CREATE_ROOM|Load", "ERR|4096|")
            request(c, "JOIN_ROOM|1")
            request(c, "JOIN_ROOM|1", "ERR|4031|")
        if count == 100:
            connect("overflow", "ERR|5000|").close()
            print("Client 101 → ERR|5000")
        owner, *bidders = clients
        request(owner, f"ADD_ITEM|1|Book|10000|{(rounds+2)*10000}|demo", "OK|201|")
        request(owner, "START_AUCTION|1")
        for c in clients:
            request(c, "PING")
            c.notifications.clear()

        barrier = Barrier(len(bidders), timeout=8)

        def bid(c):
            barrier.wait()
            start = perf_counter()
            reply = request(c, f"BID|1|1|{price}", ("OK|200|1|", "ERR|4092|", "ERR|4093|"))
            return c.name, reply, 1000 * (perf_counter() - start)

        times = []
        with ThreadPoolExecutor(len(bidders)) as pool:
            start = perf_counter()
            for r in range(rounds):
                price = (r + 2) * 10000
                results = list(pool.map(bid, bidders))
                winners = [name for name, reply, _ in results if reply.startswith("OK|")]
                assert len(winners) == 1, results
                for c in clients:
                    c.wait_for_notification(f"NEW_BID|1|{winners[0]}|{price}", timeout=5)
                times.extend(ms for _, _, ms in results)
            elapsed = perf_counter() - start
        bidders[0].close()
        assert owner.wait_for_notification("USER_LEFT|user1", timeout=5) == "NOTIFY|USER_LEFT|user1"
        for c in bidders[1:]:
            c.close()
        request(owner, "PING", "OK|200|PONG")
        request(owner, "PING|extra", "ERR|4000|")
        request(owner, "INVALID", "ERR|4001|")
        fresh = connect("reconnect")
        request(fresh, "LOGIN|user1|demo")
        request(fresh, "PING", "OK|200|PONG")
        times.sort()
        print(f"{count} clients, {len(times)} BID, {rounds} accepted, "
              f"{len(times)/elapsed:.1f} BID/s, p50={times[len(times)//2]:.2f} ms, "
              f"p95={times[ceil(.95*len(times))-1]:.2f} ms, max={times[-1]:.2f} ms")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--clients", type=int, default=30)
    parser.add_argument("--rounds", type=int, default=10)
    args = parser.parse_args()
    if not 3 <= args.clients <= 100 or args.rounds < 1:
        parser.error("Require 3–100 clients and at least one round")
    run(args.clients, args.rounds)
