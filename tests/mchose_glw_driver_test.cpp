// Exercise the production driver with simulated replies; no hardware access.
#include "../src/drivers/drivers.h"

#include <cassert>
#include <cstdio>

namespace {
std::vector<std::vector<std::vector<BYTE>>> script;  // replies queued per delivered frame
std::vector<std::vector<BYTE>> writes, fallbackFrames;  // frames passed to Write / SetOutputAndRead
std::vector<std::vector<BYTE>> pending;
size_t scripted = 0;
int opens = 0;
int fallbacks = 0;
bool openOk = true;
bool writeOk = true;  // false: no interrupt OUT pipe, WriteFile fails like it does on the receiver

HidColl Collection(USHORT pid = 0x3033, USHORT page = 0x0001, USHORT usage = 0x0000, USHORT len = 65) {
    HidColl c;
    c.path = L"test-receiver";
    c.product = L"MCHOSE K99 V3 2.4G";
    c.vid = 0x3837;
    c.pid = pid;
    c.caps.UsagePage = page;
    c.caps.Usage = usage;
    c.caps.InputReportByteLength = len;
    c.caps.OutputReportByteLength = len;
    return c;
}

// One 65-byte input report as the receiver sends it, report ID byte included:
//   00 | AA cmd 00 sum len offLo offHi data...
// Read() drops the leading 0 byte, so the driver parses AA cmd 00 sum len offLE data... and finds
// the payload length at index 4, the block offset at 5..6 and data[0] at 7.
std::vector<BYTE> Reply(BYTE cmd, int level = -1, bool charging = false, BYTE len = 56, BYTE offLo = 0) {
    std::vector<BYTE> r(65, 0);
    r[1] = 0xAA;
    r[2] = cmd;
    r[3] = 0x00;
    r[4] = 0x00;   // checksum: the driver does not verify it
    r[5] = len;    // payload length
    r[6] = offLo;  // offset, low byte
    r[7] = 0x00;   // offset, high byte
    if (level >= 0) r[8 + 33] = (BYTE)(charging ? (level | 0x80) : level);  // data[33]
    return r;
}

PollContext Poll(std::vector<std::vector<std::vector<BYTE>>> perWrite, std::vector<HidColl> colls = { Collection() }) {
    script = std::move(perWrite);
    writes.clear();
    fallbackFrames.clear();
    pending.clear();
    scripted = 0;
    opens = 0;
    fallbacks = 0;
    PollContext ctx;
    ctx.colls = std::move(colls);
    PollMchoseGlw(ctx);
    return ctx;
}
}  // namespace

bool HidDev::Open(const HidColl& c) {
    ++opens;
    if (!openOk) return false;
    c_ = c;
    h_ = reinterpret_cast<HANDLE>(1);
    overlapped_ = true;
    return true;
}
void HidDev::Close() { h_ = INVALID_HANDLE_VALUE; }
void HidDev::Flush() { pending.clear(); }
bool HidDev::Write(const std::vector<BYTE>& data, int) {
    writes.push_back(data);
    if (!writeOk) return false;  // ERROR_INVALID_PARAMETER: the collection has no interrupt OUT pipe
    size_t i = scripted++;
    pending = i < script.size() ? script[i] : std::vector<std::vector<BYTE>>{};
    return true;
}
// The control-pipe fallback: arm the read, then send the same report as SET_REPORT. Returns the
// first reply with the "no report ID" byte dropped, like src/hid.cpp does.
int HidDev::SetOutputAndRead(const std::vector<BYTE>& data, std::vector<BYTE>& out, int timeoutMs) {
    assert(timeoutMs > 0 && timeoutMs <= 1200);
    ++fallbacks;
    fallbackFrames.push_back(data);
    size_t i = scripted++;
    pending = i < script.size() ? script[i] : std::vector<std::vector<BYTE>>{};
    if (pending.empty()) return -1;
    out = pending.front();
    pending.erase(pending.begin());
    if (!out.empty() && out[0] == 0) out.erase(out.begin());
    return (int)out.size();
}
int HidDev::Read(std::vector<BYTE>& out, int timeoutMs) {
    assert(timeoutMs > 0 && timeoutMs <= 1200);
    if (pending.empty()) return -1;
    out = pending.front();
    pending.erase(pending.begin());
    // Same as the real transport (src/hid.cpp): drop the "no report ID" byte, so the driver sees
    // the reply starting at the magic byte.
    if (!out.empty() && out[0] == 0) out.erase(out.begin());
    return (int)out.size();
}
std::wstring HidProduct(const HidColl& c) { return c.product; }
int Clamp100(int v) { return v < 0 ? 0 : (v > 100 ? 100 : v); }
std::wstring Hex4(USHORT v) {
    wchar_t s[8];
    swprintf(s, 8, L"%04X", v);
    return s;
}

int main() {
    // The only two frames the driver ever sends: base block, then profile block. 65 bytes with the
    // leading 0 report ID, magic 0x55, payload length 56 at offset 0, and the checksum over bytes
    // 5..64 in [4] (56 + 0 + 0 + padding).
    std::vector<BYTE> baseReq(65, 0), profileReq(65, 0);
    baseReq[1] = 0x55;
    baseReq[2] = 0x04;
    baseReq[4] = 56;
    baseReq[5] = 56;
    profileReq[1] = 0x55;
    profileReq[2] = 0x05;
    profileReq[4] = 56;
    profileReq[5] = 56;

    // Normal reply: 95 %, on battery (data[33] = 0x5F as captured on the K99 V3).
    auto ctx = Poll({ { Reply(0x04) }, { Reply(0x05, 95) } });
    assert(writes.size() == 2 && writes[0] == baseReq && writes[1] == profileReq);
    assert(ctx.out.size() == 1);
    assert(ctx.out[0].percent == 95 && !ctx.out[0].charging && !ctx.out[0].asleep);
    assert(ctx.out[0].kind == DeviceKind::Keyboard);
    assert(ctx.out[0].name == L"MCHOSE K99 V3 2.4G");
    assert(ctx.out[0].key == L"mchose-glw:3033");
    assert(ctx.out[0].via == L"2.4 GHz receiver");
    assert(ctx.out[0].graceSec > 0);
    assert(ctx.IsClaimed(0x3837, 0x3033));

    // data[10] is a constant 0x64 and must not be read as the level.
    {
        std::vector<BYTE> r = Reply(0x05, 42);
        r[8 + 10] = 0x64;
        ctx = Poll({ { Reply(0x04) }, { r } });
        assert(ctx.out.size() == 1 && ctx.out[0].percent == 42);
    }

    // Bit 7 of data[33] is the charging flag; the low 7 bits stay the level.
    ctx = Poll({ { Reply(0x04) }, { Reply(0x05, 100, true) } });
    assert(ctx.out.size() == 1 && ctx.out[0].percent == 100 && ctx.out[0].charging);

    // Unrelated reports are skipped until the matching reply arrives.
    std::vector<BYTE> noise(65, 0x11);
    ctx = Poll({ { Reply(0x04) }, { noise, Reply(0x05, 61) } });
    assert(ctx.out.size() == 1 && ctx.out[0].percent == 61);

    // A reply to another command, or with another length or offset, is not accepted.
    ctx = Poll({ { Reply(0x04) }, { Reply(0x06, 80) } });
    assert(ctx.out.empty() && !ctx.IsClaimed(0x3837, 0x3033));
    ctx = Poll({ { Reply(0x04) }, { Reply(0x05, 80, false, 32) } });
    assert(ctx.out.empty());
    ctx = Poll({ { Reply(0x04) }, { Reply(0x05, 80, false, 56, 7) } });
    assert(ctx.out.empty());

    // Keyboard asleep: the receiver answers nothing at all, not even the base block.
    ctx = Poll({});
    assert(ctx.out.empty() && !ctx.IsClaimed(0x3837, 0x3033));

    // Base block answers but the profile block does not: nothing usable, nothing claimed.
    ctx = Poll({ { Reply(0x04) } });
    assert(ctx.out.empty() && !ctx.IsClaimed(0x3837, 0x3033));

    // An unpopulated profile block (level 0) is not reported as 0 %.
    ctx = Poll({ { Reply(0x04) }, { Reply(0x05, 0) } });
    assert(ctx.out.empty());

    // Exact matching: another PID, the silent vendor collection, a shorter report and a
    // differently branded receiver on the same PID are never probed.
    auto ok_script = [] { return std::vector<std::vector<std::vector<BYTE>>>{ { Reply(0x04) }, { Reply(0x05, 80) } }; };
    ctx = Poll(ok_script(), { Collection(0x1014) });
    assert(opens == 0 && writes.empty() && ctx.out.empty());
    ctx = Poll(ok_script(), { Collection(0x3033, 0xFF31, 0x0074) });
    assert(opens == 0 && writes.empty() && ctx.out.empty());
    ctx = Poll(ok_script(), { Collection(0x3033, 0x0001, 0x0000, 16) });
    assert(opens == 0 && writes.empty() && ctx.out.empty());
    {
        HidColl other = Collection();
        other.product = L"2.4G Wireless Receiver";
        ctx = Poll(ok_script(), { other });
        assert(opens == 0 && writes.empty() && ctx.out.empty());
    }

    // With the silent vendor collection listed first, only 0001:0000 is used.
    ctx = Poll(ok_script(), { Collection(0x3033, 0xFF31, 0x0074), Collection() });
    assert(opens == 1 && ctx.out.size() == 1 && ctx.out[0].percent == 80);

    // Already claimed by another driver: untouched.
    {
        script = ok_script();
        writes.clear();
        opens = 0;
        PollContext claimed;
        claimed.colls = { Collection() };
        claimed.Claim(0x3837, 0x3033);
        PollMchoseGlw(claimed);
        assert(opens == 0 && writes.empty() && claimed.out.empty());
    }

    // Open failure (another program holds the collection): no device, no crash.
    openOk = false;
    ctx = Poll(ok_script());
    assert(ctx.out.empty() && writes.empty());
    openOk = true;

    // Same receiver, but the collection has no interrupt OUT pipe (the case the USBPcap trace shows:
    // WriteFile fails and M HUB sends SET_REPORT). The driver must fall back to the control pipe and
    // parse the same reading out of the reply that path returns.
    writeOk = false;
    ctx = Poll({ { Reply(0x04) }, { Reply(0x05, 92, true) } });
    assert(fallbacks == 2 && fallbackFrames.size() == 2);
    assert(fallbackFrames[0] == baseReq && fallbackFrames[1] == profileReq);
    assert(ctx.out.size() == 1 && ctx.out[0].percent == 92 && ctx.out[0].charging);
    assert(ctx.IsClaimed(0x3837, 0x3033));

    // Control-pipe fallback with a sleeping keyboard: the SET_REPORT is never answered, so nothing is
    // reported and nothing is claimed - the same outcome as the silent Write path.
    ctx = Poll({});
    assert(fallbacks == 1);
    assert(ctx.out.empty() && !ctx.IsClaimed(0x3837, 0x3033));
    writeOk = true;

    std::puts("mchose_glw driver test passed");
    return 0;
}
