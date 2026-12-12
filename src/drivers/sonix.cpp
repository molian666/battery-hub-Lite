// SONiX keyboards on their 2.4 GHz dongle: AJAZZ AK820 MAX ("AJAZZ AK820 MAX 2.4G", 05AC:024F, tested),
// AULA F108 Pro (same 05AC:024F dongle) and AJAZZ AK980 V2 (0C45:FEFE). The dongle reuses Apple's
// vendor id, so it is also matched by its vendor collection: interface 3, usage page FF60 / usage 61,
// 33-byte input and output reports (report id 0 + 32 bytes).
//   request [20 01 00 ... sum]          sum = byte sum of the 31 bytes before it
//   reply   [20 01 00 level ... sum]    level in percent; same checksum
// The keyboard only reports its level while it is switched to 2.4G mode. The protocol is read-only.
// From github.com/donglover69/sonix-keyboard-studio (README, "2.4G dongles").
//
// Colorful 青羽98 Pro (QY98 Pro) keyboards share the same 05AC:024F dongle and FF60:0061
// collection but speak a different read-only protocol:
//   request [AA 10 08 18 00 00 01 00 ...]  (33 bytes incl. report id 0)
//   reply   [55 10 08 18 ... charging level ...]  level at offset 25, charging flag at offset 26
//                                                  (0 = discharging, non-zero = charging)
// Verified against a Colorful 青羽98 Pro keyboard (78% reported). The keyboard does NOT answer while asleep:
// it must be woken by pressing a key. Queries cannot wake it, so a sleeping keyboard is simply
// reported as disconnected; graceSec keeps the last known level for a while.
#include "drivers.h"

namespace {

const std::pair<USHORT, USHORT> kDongles[] = { { 0x05AC, 0x024F }, { 0x0C45, 0xFEFE } };

const size_t kLen = 32;  // payload bytes after the report id; the last one is the checksum

BYTE Sum(const std::vector<BYTE>& b, size_t from, size_t n) {
    unsigned s = 0;
    for (size_t i = from; i < from + n; i++) s += b[i];
    return (BYTE)(s & 0xFF);
}

// Returns the level byte, or -1 when the dongle did not answer.
int QueryLevel(HidDev& d) {
    std::vector<BYTE> req(1 + kLen, 0);  // [0] = report id 0
    req[1] = 0x20;
    req[2] = 0x01;
    req[kLen] = Sum(req, 1, kLen - 1);
    d.Flush();
    if (!d.Write(req)) return -1;
    ULONGLONG end = GetTickCount64() + 500;
    for (;;) {
        int left = (int)((LONGLONG)end - (LONGLONG)GetTickCount64());
        if (left <= 0) return -1;
        std::vector<BYTE> r;
        int n = d.Read(r, left);  // report id 0 is stripped: r[0] is the first payload byte
        if (n < 0) return -1;
        if (n < (int)kLen || r[0] != 0x20 || r[1] != 0x01) continue;
        if (r[kLen - 1] != Sum(r, 0, kLen - 1)) continue;
        return r[3];
    }
}

// Colorful 青羽98 Pro variant: AA 10 08 18 request, 55 10 08 18 reply, level at byte 25,
// charging flag at byte 26 (0 = discharging, non-zero = charging).
// A single query is enough when the keyboard is awake. It does NOT respond while asleep and
// cannot be woken by software (only by pressing a key), so there is no point in a long
// retry loop here: one short attempt keeps a sleeping keyboard from stalling the poll thread.
// Returns the level (0..100) or -1; writes the charging flag through *charging when provided.
int QueryLevelQy98(HidDev& d, bool* charging = nullptr) {
    std::vector<BYTE> req(1 + kLen, 0);  // [0] = report id 0
    req[1] = 0xAA;
    req[2] = 0x10;
    req[3] = 0x08;
    req[4] = 0x18;
    req[7] = 0x01;
    d.Flush();
    if (!d.Write(req)) return -1;
    ULONGLONG end = GetTickCount64() + 800;
    for (;;) {
        int left = (int)((LONGLONG)end - (LONGLONG)GetTickCount64());
        if (left <= 0) return -1;
        std::vector<BYTE> r;
        int n = d.Read(r, left);
        if (n < 0) return -1;
        if (n < 27 || r[0] != 0x55 || r[1] != 0x10 || r[2] != 0x08 || r[3] != 0x18) continue;
        if (charging) *charging = r[26] != 0;
        return r[25];  // 0..100
    }
}

// Battery Hub table.js: AULA F87ProV2D can acknowledge 20 01 with zero
// even when awake. GET_DEVICE_INFO carries its actual level at offset 25.
int QueryAulaInfo(HidDev& d, bool& charging) {
    std::vector<BYTE> req(1 + kLen, 0);
    req[1] = 0xAA;
    req[2] = 0x10;
    req[3] = 0x18;
    d.Flush();
    if (!d.Write(req)) return -1;
    const ULONGLONG deadline = GetTickCount64() + 650;
    for (;;) {
        const auto now = GetTickCount64();
        if (now >= deadline) return -1;
        std::vector<BYTE> r;
        const int n = d.Read(r, int(deadline - now));
        if (n <= 0) return -1;
        if (n < 27 || r[0] != 0x55 || r[1] != 0x10 || r[2] != 0x18 ||
            r[3] || r[4] || !r[25] || r[25] > 100) continue;
        charging = r[26] == 1 || r[26] == 2;
        return r[25];
    }
}

std::wstring KeyboardName(const HidColl& c) {
    std::wstring name = HidProduct(c);
    const std::wstring suffix = L" 2.4G";
    if (name.size() > suffix.size() && name.compare(name.size() - suffix.size(), suffix.size(), suffix) == 0)
        name.resize(name.size() - suffix.size());
    return name.empty() ? L"Wireless keyboard" : name;
}

}  // namespace

void PollSonix(PollContext& ctx) {
    for (auto [vid, pid] : kDongles) {
        if (ctx.IsClaimed(vid, pid)) continue;
        for (const HidColl* c : ctx.Find(vid, pid, [](const HidColl& c) {
                 return c.iface == 3 && c.page() == 0xFF60 && c.usage() == 0x0061 && c.outLen() == 1 + kLen &&
                        c.inLen() == 1 + kLen;
             })) {
            HidDev d;
            if (!d.Open(*c)) continue;
            bool charging = false;
            int level = QueryLevel(d);
            if (vid == 0x0C45 && pid == 0xFEFE && (level <= 0 || level > 100)) {
                const int alternate = QueryAulaInfo(d, charging);
                if (alternate > 0) level = alternate;
            }
            if (level < 0) level = QueryLevel(d);
            if (level < 0) level = QueryLevelQy98(d, &charging);
            // Keep a known AULA receiver discoverable while its keyboard sleeps.
            if (level < 0 && (vid != 0x0C45 || pid != 0xFEFE ||
                              KeyboardName(*c).find(L"AULA") == std::wstring::npos)) continue;
            DeviceStatus s;
            s.key = L"sonix:" + Hex4(vid) + L":" + Hex4(pid);
            s.name = KeyboardName(*c);
            s.kind = DeviceKind::Keyboard;
            s.via = L"2.4 GHz receiver";
            s.connected = level >= 1 && level <= 100;  // 0: keyboard off, out of range or in another mode
            if (s.connected) s.percent = level;
            s.charging = s.connected && charging;
            s.graceSec = 1800;  // keep the last value if a sleeping keyboard stops answering
            ctx.Add(s, vid, pid);
            break;
        }
    }
}
