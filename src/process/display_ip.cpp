// SPDX-License-Identifier: MPL-2.0
#include "nbt/core/unique_fd.hpp"
#include "nbt/process/display.hpp"
#include "nbt/process/guidance_body.hpp"
#include "nbt/process/someip_service.hpp"
#include <new>
#include <poll.h>
#include <stdio.h>
#include <sys/socket.h>
namespace nbt {
namespace process {
namespace {
using Body = GuidanceBody;
unsigned direction(unsigned turn) {
    if (turn <= 2) {
        return 1;
    }
    if (turn <= 6) {
        return 2 + (turn % 2 == 0);
    }
    if (turn <= 8) {
        return turn - 1;
    }
    if (turn <= 10) {
        return turn - 5;
    }
    if (turn <= 12) {
        return turn - 3;
    }
    if (turn == 21 || turn == 22) {
        return turn + 7;
    }
    if (turn == 25 || turn == 26) {
        return turn + 12;
    }
    if (turn == 27 || turn == 28) {
        return turn + 5;
    }
    return turn == 39 ? 10 : 0;
}
class Guidance : public Display {
    const char *dir_;
    SomeipService service_;
    core::UniqueFd socket_;
    uint16_t session_;
    nbt_hud_frame previous_;
    bool wire(uint8_t kind, const uint8_t *payload, size_t size) {
        uint8_t record[400];
        int n = nbt_someip_wire_encode(kind, 0, 0, payload, size, record, sizeof(record));
        return n > 0 && send(socket_.get(), record, size_t(n), 0) == n;
    }
    bool request(unsigned method, Body &body) {
        if (!body.complete() || !guidanceIdle(dir_)) {
            return false;
        }
        if (!++session_) {
            session_ = 1;
        }
        Body message(0);
        message.half(0xb006);
        message.half(method);
        message.word(body.size + 8);
        message.half(0x4e46);
        message.half(session_);
        message.half(257);
        message.half(0);
        if (body.size > sizeof(message.bytes) - 16) {
            return false;
        }
        memcpy(message.bytes + 16, body.bytes, body.size);
        if (!wire(NBT_SOMEIP_SEND, message.bytes, 16 + body.size)) {
            return false;
        }
        for (int i = 0; i < 4; i++) {
            struct pollfd fd = {socket_.get(), POLLIN, 0};
            if (poll(&fd, 1, 120) <= 0) {
                return false;
            }
            uint8_t buf[NBT_SOMEIP_WIRE_MAX];
            ssize_t n = recv(fd.fd, buf, sizeof(buf), 0);
            nbt_someip_datagram d;
            if (n <= 0 || nbt_someip_wire_decode(buf, size_t(n), &d) || d.link || d.argument) {
                return false;
            }
            if (d.kind == NBT_SOMEIP_OPENED) {
                continue;
            }
            nbt_someip_header h;
            if (d.kind != NBT_SOMEIP_RECV || nbt_someip_message_parse(d.payload, d.size, &h)) {
                return false;
            }
            if (h.service == 65535 && h.method == 0x8000) {
                continue;
            }
            return h.service == 0xb006 && h.method == method && h.client == 0x4e46 &&
                   h.session == session_ && h.type == 128 && !h.code;
        }
        return false;
    }
    bool state(unsigned status) {
        Body b;
        b.state(status);
        return request(9, b);
    }
    bool commit(bool visible) {
        Body list, flush;
        list.maneuvers(visible);
        return request(12, list) && request(4, flush);
    }
    bool update(const nbt_hud_frame &f) {
        const bool turn = f.kind == NBT_HUD_TURN;
        char line[100], metres[16] = {};
        displayText(f, line);
        if (turn) {
            snprintf(metres, sizeof(metres), "%u", unsigned(nbt_hud_number(f)));
        }
        Body allocate, road, ref, dist, next;
        allocate.word(3u << 24);
        allocate.byte(3);
        road.model(3, 4);
        road.half(0x656e);
        road.string(line);
        ref.model(39, 2, 40);
        ref.half(0);
        ref.word(10);
        ref.word(4);
        ref.word(3u << 24);
        ref.half(0);
        dist.distance(turn ? double(nbt_hud_number(f)) : 0, metres);
        next.maneuver(turn ? direction(f.detail) : 0, false);
        const bool fresh = previous_.kind == NBT_HUD_CLEAR;
        return (!fresh || (state(1) && request(2, allocate))) && request(3, road) &&
               request(14, ref) && request(10, dist) && request(10, next) && commit(true) &&
               state(2);
    }

public:
    explicit Guidance(const char *dir) : dir_(dir), session_(0), previous_() {
    }
    bool open() {
        int pair[2];
        nbt_someip_policy policy;
        if (nbt_someip_policy_parse("kombi:b006:0002-0004+0009-000a+000c+000e", &policy) ||
            socketpair(AF_UNIX, SOCK_DGRAM, 0, pair)) {
            return false;
        }
        socket_.reset(pair[0]);
        core::UniqueFd owner(pair[1]);
        if (!service_.start("display", policy, pair[1])) {
            return false;
        }
        owner.release();
        return true;
    }
    unsigned capabilities() const override {
        return 7;
    }
    bool tick(const nbt_hud_packet &p, uint64_t, const uint8_t *) override {
        const nbt_hud_frame &f = p.frame;
        if (f.kind == NBT_HUD_YIELD) {
            if (previous_.kind && !wire(NBT_SOMEIP_CLOSE, NULL, 0)) {
                return false;
            }
            previous_.kind = NBT_HUD_CLEAR;
            return true;
        }
        if (!f.kind && !previous_.kind) {
            return true;
        }
        memcpy(previous_.time, f.time, sizeof(f.time));
        if (!memcmp(&previous_, &f, sizeof(f))) {
            return true;
        }
        const uint8_t name[] = {'k', 'o', 'm', 'b', 'i'};
        if (!previous_.kind && !wire(NBT_SOMEIP_OPEN, name, sizeof(name))) {
            return false;
        }
        if (!f.kind) {
            if (!state(5) || !state(0) || !commit(false)) {
                return false;
            }
        } else if (!update(f)) {
            return false;
        }
        if (!f.kind && !wire(NBT_SOMEIP_CLOSE, NULL, 0)) {
            return false;
        }
        previous_ = f;
        return true;
    }
};
} // namespace
std::unique_ptr<Display> ipDisplay(const char *dir) {
    std::unique_ptr<Guidance> g(new (std::nothrow) Guidance(dir));
    if (!g || !g->open()) {
        return std::unique_ptr<Display>();
    }
    return std::unique_ptr<Display>(g.release());
}
} // namespace process
} // namespace nbt
