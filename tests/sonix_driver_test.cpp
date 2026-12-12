#include "../src/drivers/drivers.h"
#include <cassert>
static BYTE primary, fallback, state;
static bool alternate;
static int requests;
bool HidDev::Open(const HidColl&) { return true; }
void HidDev::Close() {}
void HidDev::Flush() {}
std::wstring HidProduct(const HidColl&) { return L"AULA F87ProV2D Dongle"; }
std::wstring Hex4(USHORT v) { return std::to_wstring(v); }
bool HidDev::Write(const std::vector<BYTE>& req, int) {
    assert(req.size() == 33);
    alternate = req[1] == 0xaa;
    if (alternate) assert(req[2] == 0x10 && req[3] == 0x18);
    else assert(req[1] == 0x20 && req[2] == 1);
    ++requests;
    return true;
}
int HidDev::Read(std::vector<BYTE>& r, int) {
    r.assign(32, 0);
    if (alternate) {
        if (!fallback) return -1;
        r[0]=0x55; r[1]=0x10; r[2]=0x18; r[25]=fallback; r[26]=state;
        fallback=0;
    } else {
        r[0]=0x20; r[1]=1; r[3]=primary; r[31]=33+primary;
    }
    return 32;
}
DeviceStatus poll(BYTE first, BYTE second, BYTE charge=0) {
    requests=0; primary=first; fallback=second; state=charge;
    PollContext ctx;
    HidColl c;
    c.vid=0x0c45; c.pid=0xfefe; c.iface=3;
    c.caps.UsagePage=0xff60; c.caps.Usage=0x61;
    c.caps.InputReportByteLength=c.caps.OutputReportByteLength=33;
    ctx.colls.push_back(c);
    PollSonix(ctx);
    assert(ctx.out.size()==1);
    return ctx.out.front();
}
int main() {
    auto s=poll(0,100);
    assert(s.connected && s.percent==100 && !s.charging && requests==2);
    s=poll(0,73,2);
    assert(s.percent==73 && s.charging);
    assert(poll(45,99).percent==45 && requests==1);
    assert(!poll(0,255).connected);
    assert(!poll(0,0).connected);
}
