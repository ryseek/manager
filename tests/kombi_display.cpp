// SPDX-License-Identifier: MPL-2.0
#include "nbt/process/display_pip.hpp"
#include <assert.h>
#include <initializer_list>
#include <utility>
#include <vector>

namespace {
using namespace nbt::kombi;
using nbt::process::Display;
struct Guidance final : Display {
    unsigned last = 0;
    unsigned capabilities() const override {
        return 7;
    }
    bool tick(const nbt_hud_packet &p, uint64_t, const uint8_t *) override {
        last = p.frame.kind;
        return true;
    }
};
struct Device final : Guard, Receiver {
    Vehicle state = Vehicle::Parked;
    uint8_t selected = 0, active = 0;
    unsigned discoveries = 0, writes = 0, opens = 0, clears = 0, yields = 0;
    bool live = true;
    std::vector<uint8_t> image;
    Vehicle read() override {
        return state;
    }
    uint8_t discover() override {
        ++discoveries;
        return selected;
    }
    bool start(uint8_t target) override {
        assert(!active && target == selected);
        ++opens;
        active = target;
        return true;
    }
    bool service() override {
        assert(active);
        return live && active == selected;
    }
    bool write(const uint8_t *p, size_t size) override {
        assert(active && (size == nbt_hud_video_bytes(active) || size == NBT_HUD_CANVAS_BYTES));
        ++writes;
        image.assign(p, p + size);
        return true;
    }
    bool close(Finish reason) override {
        assert(active);
        active = 0;
        if (reason == Finish::Yield) {
            ++yields;
        } else {
            ++clears;
        }
        return true;
    }
};
void exercise(bool j29, uint8_t target) {
    Device d;
    d.selected = target;
    std::unique_ptr<Guidance> g(new (std::nothrow) Guidance());
    Guidance *typed = g.get();
    auto driver = nbt::process::pipDisplay(std::move(g), d, d, j29);
    const uint64_t now = timeMs();
    nbt_hud_packet p = {};
    p.frame = nbt_hud_make(NBT_HUD_IMAGE, now);
    memset(p.pixels, 0x55, sizeof(p.pixels));
    p.pixels[0] = 0x95;
    p.pixels[NBT_HUD_BYTES - 1] = 0x57;
    d.state = Vehicle::Unknown;
    assert(driver->capabilities() == 7 && driver->tick(p, now) && !d.opens);
    d.state = Vehicle::Parked;
    assert(driver->capabilities() == 63 && driver->tick(p, now));
    assert(d.writes == 1 && d.opens == 1 && d.active == target);
    unsigned w, h;
    assert(dimensions(target, w, h));
    const unsigned fit = h * 160 / 96, left = (w - fit) / 2;
    const uint8_t cyan[] = {255, 238, 0, 255}, amber[] = {0, 186, 255, 255};
    assert(!memcmp(&d.image[4 * left], cyan, 4));
    assert(!memcmp(&d.image[4 * ((h - 1) * w + left + fit - 1)], amber, 4));
    assert(!d.image[0] && d.image[w / 2 * 4] == 255);
    assert(driver->tick(p, now) && d.writes == 1);
    p.frame = nbt_hud_make(NBT_HUD_TURN, now, 500, 7);
    assert(driver->tick(p, now) && d.clears == 1 && typed->last == NBT_HUD_TURN);
    p.frame = nbt_hud_make(NBT_HUD_DRAW, now, 0, 1);
    const uint8_t box[] = {159, 95, 0, 0, 3, 1};
    memcpy(p.frame.label, box, sizeof(box));
    assert(driver->tick(p, now) && typed->last == NBT_HUD_CLEAR);
    assert(d.writes == 2 && !memcmp(&d.image[4 * left], amber, 4));
    // A native frame retains every colour. A fixed-size canvas goes to
    // the same receiver, which handles destination-specific cropping.
    std::vector<uint8_t> bgra(NBT_HUD_CANVAS_BYTES, 0x72);
    p.frame = nbt_hud_make(NBT_HUD_VIDEO, now, 0, target);
    assert(driver->tick(p, now, bgra.data()) && driver->target() == target);
    assert(d.image.size() == nbt_hud_video_bytes(target) && d.image.front() == 0x72);
    assert(driver->tick(p, now, bgra.data()) && d.writes == 3);
    p.frame = nbt_hud_make(NBT_HUD_IMAGE, now);
    d.state = Vehicle::FactoryNavigation;
    assert(driver->tick(p, now) && d.yields == 1 && d.clears == 1);
    d.state = Vehicle::Parked;
    assert(driver->tick(p, now) && d.active);
    d.state = Vehicle::LeavingPark;
    assert(driver->tick(p, now) && !d.active && d.clears == 2);
    d.state = Vehicle::Parked;
    assert(driver->tick(p, now) && d.active);
    d.selected = 0;
    assert(driver->tick(p, now) && !d.active && d.yields == 2);
    assert(driver->capabilities() == 7 && driver->tick(p, now + 100) && !d.active);
    d.selected = target;
    assert(driver->tick(p, now + 1010) && d.active && driver->capabilities() == 63);
    p.frame = nbt_hud_make(NBT_HUD_YIELD, now);
    assert(driver->tick(p, now) && !d.active && d.yields == 3 && d.clears == 2);
}
void reject(bool j29, uint8_t target) {
    Device d;
    d.selected = target;
    auto driver = nbt::process::pipDisplay(std::unique_ptr<Display>(new (std::nothrow) Guidance()),
                                           d, d, j29);
    nbt_hud_packet p = {};
    p.frame = nbt_hud_make(NBT_HUD_IMAGE, timeMs());
    assert(driver->tick(p, timeMs()) && !d.opens && driver->capabilities() == 7);
}
void supraRouting() {
    Device d;
    d.selected = NBT_HUD_460_237;
    std::unique_ptr<Guidance> g(new (std::nothrow) Guidance());
    Guidance *typed = g.get();
    auto driver = nbt::process::pipDisplay(std::move(g), d, d, true);
    const uint64_t now = timeMs();
    nbt_hud_packet p = {};
    p.frame = nbt_hud_make(NBT_HUD_TURN, now, 200, 7);
    assert(driver->tick(p, now));
    // A HUD-sized video request must not clear a turn or probe the sink.
    std::vector<uint8_t> pixels(NBT_HUD_CANVAS_BYTES, 0x42);
    p.frame = nbt_hud_make(NBT_HUD_VIDEO, now, 0, NBT_HUD_277_160);
    assert(driver->tick(p, now, pixels.data()) && typed->last == NBT_HUD_TURN);
    assert(!d.discoveries && !d.opens && !driver->target());
    p.frame = nbt_hud_make(NBT_HUD_VIDEO, now, 0, NBT_HUD_CANVAS);
    assert(driver->tick(p, now, pixels.data()) && driver->target() == NBT_HUD_460_237);
    assert(d.writes == 1 && d.image == pixels);
    // A change away from the cluster must yield without blanking the new owner.
    d.selected = NBT_HUD_277_160;
    assert(driver->tick(p, now, pixels.data()) && !driver->target());
    assert(d.yields == 1 && !d.clears && d.writes == 1);
    assert(driver->tick(p, now + 100, pixels.data()) && !driver->target() && d.opens == 1);
    d.selected = NBT_HUD_460_237;
    p.frame = nbt_hud_make(NBT_HUD_VIDEO, timeMs(), 0, NBT_HUD_460_237);
    assert(driver->tick(p, now + 1010, pixels.data()) && driver->target() == NBT_HUD_460_237);
    assert(d.opens == 2 && d.writes == 2);
}
} // namespace

void sharedDisplayTests() {
    exercise(false, NBT_HUD_277_160);
    exercise(false, NBT_HUD_620_313);
    exercise(true, NBT_HUD_460_237);
    reject(false, NBT_HUD_460_237);
    reject(true, NBT_HUD_277_160);
    reject(true, NBT_HUD_620_313);
    for (bool j29 : {true, false}) {
        reject(j29, NBT_HUD_250_116);
        reject(j29, NBT_HUD_184_89);
    }
    supraRouting();
}
