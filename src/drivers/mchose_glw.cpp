// MCHOSE keyboards on the 2.4 GHz receiver with PID 3837:3033 (product string "MCHOSE K99 V3
// 2.4G"). The receiver serves the whole MCHOSE keyboard family - G75 V2, G87 V2, K87S and K99 V3
// all sit on this PID (M HUB's cardList.json) - while the mice on vendor id 3837 use other
// protocols, so the product string is checked before probing.
//
// The receiver exposes nine collections; only the keyboard collection 0001:0000 (65-byte input and
// output reports) answers. FF31:0074 looks like the natural vendor channel but stays silent on
// every frame tried, and the AULA/BY style 20-byte request (13 4A ...) is ignored as well.
// One unnumbered 64-byte payload is exchanged per read:
//   request: 00 | 55 cmd 00 sum len offsetLE 00 00 ...
//   reply:   00 | AA cmd 00 sum len offsetLE data...
// sum is the low byte of the running total of payload bytes 5..63 (len, offset and padding
// included). cmd 04 reads the base block, cmd 05 the active profile block; both start at offset 0
// with len 56. In the profile block data[33] holds the level in its low 7 bits and the charging
// flag in bit 7. data[10] stays at 0x64 whatever the charge is, so reading it shows a permanent
// 100 %.
// Protocol: recovered from a USBPcap trace of M HUB (the web driver) on a K99 V3 and confirmed
// against it over several charge cycles; the layout matches the G87 V2 GLW documentation in
// myfinder-device-battery (engine/upstream-protocols.md). 95 % in the frame is shown as 100 % by
// M HUB and 92 % as 90 %: the web UI buckets the value to 10 % steps (BATTERY_RANGE_TO_LEVEL),
// while the frame itself carries the exact percentage.
// A sleeping keyboard is not answered at all (not even by cmd 04) and starts answering again on
// the next key press, so a timeout means "asleep", not "unsupported".
#include "drivers.h"

namespace {

constexpr USHORT kVid = 0x3837;
constexpr USHORT kPid = 0x3033;
constexpr USHORT kPage = 0x0001;
constexpr USHORT kUsage = 0x0000;
constexpr size_t kReportLen = 65;  // report ID plus 64 payload bytes
constexpr BYTE kReqMagic = 0x55;
constexpr BYTE kRepMagic = 0xAA;
constexpr BYTE kCmdBase = 0x04;
constexpr BYTE kCmdProfile = 0x05;
constexpr BYTE kBlockLen = 56;  // bytes the receiver returns from offset 0
constexpr size_t kLevelIndex = 33;
// One absolute deadline shared by both exchanges, so the fallback transport cannot double the
// budget. An awake keyboard answers each block in well under 100 ms; a sleeping one never answers
// at all (not even the base block), so this only bounds the cost of a receiver whose keyboard is
// off. Each transfer underneath is bounded too: WriteFile 500 ms (HidDev::Write's default), the
// SET_REPORT ioctl 1000 ms (hid.cpp's kCtrlTimeoutMs), and the reply wait below - which is why the
// worst case lands a little above this deadline instead of at twice it (arithmetic in SendFrame).
constexpr ULONGLONG kDeadlineMs = 1200;
constexpr int kReplyWaitMs = 400;  // cap on SetOutputAndRead's read wait; awake answers arrive < 100 ms

std::vector<BYTE> BuildRequest(BYTE cmd, BYTE len, USHORT offset) {
    std::vector<BYTE> f(kReportLen, 0);
    f[0] = 0x00;  // no report ID on this collection
    f[1] = kReqMagic;
    f[2] = cmd;
    f[5] = len;
    f[6] = (BYTE)(offset & 0xFF);
    f[7] = (BYTE)(offset >> 8);
    BYTE sum = 0;
    for (size_t i = 5; i < f.size(); ++i) sum = (BYTE)(sum + f[i]);
    f[4] = sum;
    return f;
}

// A collection with an interrupt OUT pipe takes the frame through WriteFile; one that only accepts
// SET_REPORT on the control pipe fails there with ERROR_INVALID_PARAMETER and needs the
// read-then-send path of SetOutputAndRead, which also hands back the first reply. Both carry the
// same 64-byte report, and a receiver that answers one of them answers the driver either way.
// Worst case for a receiver that never answers, control-pipe path: Write fails at once, SET_REPORT
// times out after 1000 ms, the reply wait gives up after kReplyWaitMs = 400 ms -> 1400 ms, and the
// second exchange then finds the deadline passed and does not start. A stalled OUT pipe costs its
// own WriteFile timeout instead (500 + 1000 + 400 = 1900 ms; a failed write that already used up the
// budget skips the fallback). Trying both transports never doubles either number: the fallback is
// only entered when Write failed, and one deadline bounds both exchanges.
bool SendFrame(HidDev& d, const std::vector<BYTE>& f, std::vector<BYTE>& first, ULONGLONG deadline) {
    if (d.Write(f)) return true;
    const LONGLONG left = (LONGLONG)deadline - (LONGLONG)GetTickCount64();
    if (left <= 0) return false;
    return d.SetOutputAndRead(f, first, (int)(left < kReplyWaitMs ? left : kReplyWaitMs)) >= 0;
}

// Sends one request and collects its reply into `data`. False when the collection stays silent.
bool Exchange(HidDev& d, BYTE cmd, ULONGLONG deadline, std::vector<BYTE>& data) {
    if (GetTickCount64() >= deadline) return false;
    std::vector<BYTE> first;
    if (!SendFrame(d, BuildRequest(cmd, kBlockLen, 0), first, deadline)) return false;
    for (;;) {
        const LONGLONG left = (LONGLONG)deadline - (LONGLONG)GetTickCount64();
        if (left <= 0) return false;
        std::vector<BYTE> r;
        // The control-pipe path returns its first reply directly; everything else comes from Read().
        if (!first.empty()) r.swap(first);
        else if (d.Read(r, (int)left) < 0) return false;
        // Read() already dropped the leading 0 report ID: AA cmd 00 sum len offsetLE data...
        if (r.size() < 8 || r[0] != kRepMagic || r[1] != cmd) continue;
        if (r[4] != kBlockLen) continue;
        if ((USHORT)(r[5] | (r[6] << 8)) != 0) continue;
        size_t n = r.size() - 7;
        if (n > (size_t)kBlockLen) n = (size_t)kBlockLen;
        data.assign(r.begin() + 7, r.begin() + 7 + n);
        return !data.empty();
    }
}

}  // namespace

void PollMchoseGlw(PollContext& ctx) {
    if (ctx.IsClaimed(kVid, kPid)) return;
    for (const HidColl* c : ctx.Find(kVid, kPid, [](const HidColl& c) {
             return c.page() == kPage && c.usage() == kUsage && c.inLen() >= kReportLen && c.outLen() >= kReportLen;
         })) {
        std::wstring product = HidProduct(*c);
        if (product.find(L"MCHOSE") == std::wstring::npos) continue;

        HidDev d;
        if (!d.Open(*c)) continue;
        d.Flush();
        const ULONGLONG deadline = GetTickCount64() + kDeadlineMs;
        std::vector<BYTE> base, profile;
        if (!Exchange(d, kCmdBase, deadline, base)) continue;  // answers only the GLW keyboards
        if (!Exchange(d, kCmdProfile, deadline, profile)) continue;
        if (profile.size() <= kLevelIndex) continue;
        const BYTE v = profile[kLevelIndex];
        const int level = v & 0x7F;
        if (level == 0) continue;  // an unpopulated block reads 0; a real keyboard reads 1..100

        DeviceStatus s;
        s.key = L"mchose-glw:" + Hex4(kPid);
        s.name = product;
        s.kind = DeviceKind::Keyboard;
        s.via = L"2.4 GHz receiver";
        s.percent = Clamp100(level);
        s.charging = (v & 0x80) != 0;
        // A sleeping keyboard stops answering entirely: keep the last reading for a while instead
        // of dropping it from the list on the first missed poll.
        s.graceSec = 1800;
        ctx.Add(s, kVid, kPid);
        return;
    }
}
