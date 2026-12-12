// Fallbacks that work for any vendor:
//  * HID devices exposing a standard battery usage (Generic Device Controls "Battery Strength",
//    Battery System "Absolute State Of Charge") in a feature or input report.
//  * Bluetooth devices: Windows keeps the level it reads over HFP (classic) or the GATT Battery
//    Service (LE) in a device property, the same value Settings > Bluetooth & devices shows.
#include "drivers.h"

#include <setupapi.h>
#include <cfgmgr32.h>
#include <initguid.h>
#include <devpkey.h>

#include <algorithm>
#include <cstring>
#include <cwctype>
#include <map>

std::map<std::wstring,int> ReadBleLevels(const std::set<std::wstring>& wanted);

namespace {

bool IsBatteryUsage(USHORT page, USAGE usage) {
    return (page == 0x06 && usage == 0x20) || (page == 0x85 && usage == 0x65);
}

const DEVPROPKEY kBtBattery = { { 0x104EA319, 0x6EE2, 0x4701, { 0xBD, 0x47, 0x8D, 0xDB, 0xF4, 0x25, 0xBB, 0xE5 } }, 2 };
const DEVPROPKEY kIsConnected = { { 0x83DA6326, 0x97A6, 0x4088, { 0x94, 0x53, 0xA1, 0x92, 0x3F, 0x57, 0x3B, 0x29 } }, 15 };
const DEVPROPKEY kClassOfDevice = { { 0x2BD67D8B, 0x8BEB, 0x48D5, { 0x87, 0xE0, 0x6C, 0xDA, 0x34, 0x28, 0x04, 0x0A } }, 10 };

DeviceKind KindFromClassOfDevice(UINT32 cod) {
    UINT32 major = (cod >> 8) & 0x1F, minor = (cod >> 2) & 0x3F;
    if (major == 0x04) return DeviceKind::Headset;
    if (major == 0x05) {
        if ((minor & 0x0F) == 0x01 || (minor & 0x0F) == 0x02) return DeviceKind::Gamepad;
        if ((minor >> 4) == 1) return DeviceKind::Keyboard;
        if ((minor >> 4) == 2) return DeviceKind::Mouse;
    }
    return DeviceKind::Other;
}

std::wstring StrProp(HDEVINFO di, SP_DEVINFO_DATA* dd, const DEVPROPKEY& key) {
    DEVPROPTYPE t;
    wchar_t buf[256] = {};
    if (SetupDiGetDevicePropertyW(di, dd, &key, &t, (PBYTE)buf, sizeof(buf) - sizeof(wchar_t), nullptr, 0) && t == DEVPROP_TYPE_STRING)
        return buf;
    return L"";
}

// Container properties like the category are string lists; only the first entry matters here.
std::wstring FirstStringProp(HDEVINFO di, SP_DEVINFO_DATA* dd, const DEVPROPKEY& key) {
    DEVPROPTYPE t;
    wchar_t buf[256] = {};
    if (SetupDiGetDevicePropertyW(di, dd, &key, &t, (PBYTE)buf, sizeof(buf) - sizeof(wchar_t), nullptr, 0) &&
        (t == DEVPROP_TYPE_STRING_LIST || t == DEVPROP_TYPE_STRING))
        return buf;
    return L"";
}

// Classic Bluetooth devices carry a Class of Device, but LE devices (BTHLE\DEV_...) usually do not,
// so KindFromClassOfDevice has nothing to work with and a LE keyboard or mouse ends up as "Other".
// Windows still files the device under a category for Settings > Bluetooth & devices; use it.
DeviceKind KindFromCategory(const std::wstring& c) {
    if (c == L"Input.Keyboard") return DeviceKind::Keyboard;
    if (c == L"Input.Mouse") return DeviceKind::Mouse;
    if (c == L"Input.Gaming") return DeviceKind::Gamepad;
    if (c.rfind(L"Communication.Headset", 0) == 0 || c == L"Audio.Headphones") return DeviceKind::Headset;
    return DeviceKind::Other;
}

// Bluetooth LE keyboards that also expose a mouse collection (for the knob or macros), so
// KindFromCollections would call them a mouse. Matched on the exact HID vid/pid seen on the LE link.
//  * 3151:4013 Attack Shark K86 (Rongyuan firmware) over Bluetooth, from the reporter's --dump in
//    krisgfx9/Wireless-Device-Battery-Monitor#168. Its USB ids are 3151:4011 / 4015 (OpenRGB issue 4074).
DeviceKind KindFromBleIds(USHORT vid, USHORT pid) {
    if (vid == 0x3151 && pid == 0x4013) return DeviceKind::Keyboard;
    return DeviceKind::Other;
}

std::wstring StripServiceSuffix(std::wstring n) {
    for (const wchar_t* suf : { L" Hands-Free AG", L" Hands-Free", L" Avrcp Transport", L" Stereo", L" Audio Gateway" }) {
        size_t l = wcslen(suf);
        if (n.size() > l && n.compare(n.size() - l, l, suf) == 0) return n.substr(0, n.size() - l);
    }
    return n;
}

// Container id ("{...}") of the physical device an HID interface belongs to, formatted like
// PollBluetooth's keys, or "" if unknown. Uses SetupAPI: CM_Get_Device_Interface_PropertyW is
// missing from older MinGW import libraries.
std::wstring ContainerOf(const std::wstring& path) {
    HDEVINFO di = SetupDiCreateDeviceInfoList(nullptr, nullptr);
    if (di == INVALID_HANDLE_VALUE) return L"";
    std::wstring result;
    SP_DEVICE_INTERFACE_DATA ifd{ sizeof(ifd) };
    SP_DEVINFO_DATA dd{ sizeof(dd) };
    GUID g{};
    DEVPROPTYPE t;
    if (SetupDiOpenDeviceInterfaceW(di, path.c_str(), 0, &ifd) &&
        SetupDiGetDeviceInterfaceDetailW(di, &ifd, nullptr, 0, nullptr, &dd) == FALSE && dd.DevInst &&
        SetupDiGetDevicePropertyW(di, &dd, &DEVPKEY_Device_ContainerId, &t, (PBYTE)&g, sizeof(g), nullptr, 0) &&
        t == DEVPROP_TYPE_GUID) {
        wchar_t buf[64];
        StringFromGUID2(g, buf, 64);
        result = buf;
    }
    SetupDiDestroyDeviceInfoList(di);
    return result;
}
std::wstring HidContainer(const std::wstring& path) { return ContainerOf(path); }

}  // namespace

void PollGenericHid(PollContext& ctx) {
    // Drawing tablets and pen displays (any collection on the Digitizers page 0D) are never read:
    // polling one for a battery report flipped the Y axis of an XP-Pen Deco Fun S (issue #232).
    std::vector<std::pair<USHORT, USHORT>> digitizers;
    for (const auto& c : ctx.colls)
        if (c.page() == 0x0D) digitizers.push_back({ c.vid, c.pid });
    for (const auto& c : ctx.colls) {
        if (ctx.IsClaimed(c.vid, c.pid)) continue;
        if (c.page() == 0x84 || c.page() == 0x85) continue;  // UPS / power supplies
        if (std::find(digitizers.begin(), digitizers.end(), std::make_pair(c.vid, c.pid)) != digitizers.end()) continue;
        if (!c.caps.NumberFeatureValueCaps && !c.caps.NumberInputValueCaps) continue;
        // Same physical device already shown with Windows' Bluetooth level (its HID field can read 0).
        if (!ctx.btContainers.empty() && ctx.btContainers.count(ContainerOf(c.path))) continue;
        HANDLE h = CreateFileW(c.path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (h == INVALID_HANDLE_VALUE) continue;
        PHIDP_PREPARSED_DATA pp;
        if (!HidD_GetPreparsedData(h, &pp)) { CloseHandle(h); continue; }

        // The two control transfers run through HidDev so they get hid.cpp's 1000 ms deadline:
        // HidD_GetFeature/GetInputReport have no timeout, and one hung receiver would pin the only
        // polling thread. The raw handle above stays for HidD_GetPreparsedData and the local HidP_*
        // parsing, which never touches the device. This opens each such collection twice; keeping a
        // single handle would need driver-specific state on HidDev.
        HidDev dev;
        int pct = -1;
        for (HIDP_REPORT_TYPE type : { HidP_Feature, HidP_Input }) {
            USHORT n = type == HidP_Feature ? c.caps.NumberFeatureValueCaps : c.caps.NumberInputValueCaps;
            USHORT len = type == HidP_Feature ? c.featLen() : c.inLen();
            if (!n || !len) continue;
            std::vector<HIDP_VALUE_CAPS> vc(n);
            if (HidP_GetValueCaps(type, vc.data(), &n, pp) != HIDP_STATUS_SUCCESS) continue;
            bool openFailed = false;
            for (USHORT i = 0; i < n && pct < 0; i++) {
                const auto& v = vc[i];
                USAGE u = v.IsRange ? v.Range.UsageMin : v.NotRange.Usage;
                if (!IsBatteryUsage(v.UsagePage, u)) continue;
                if (!dev.ok() && !dev.OpenFeatureOnly(c)) { openFailed = true; break; }
                std::vector<BYTE> buf;
                bool got = type == HidP_Feature ? dev.GetFeature(v.ReportID, buf) : dev.GetInputReport(v.ReportID, buf);
                if (!got) continue;
                ULONG val = 0;
                if (HidP_GetUsageValue(type, v.UsagePage, v.LinkCollection, u, &val, pp, (PCHAR)buf.data(), (ULONG)buf.size()) != HIDP_STATUS_SUCCESS)
                    continue;
                // Apple devices (Magic Trackpad / Mouse / Keyboard) report a plain percentage while
                // declaring a 0-255 range; Linux handles them with HID_BATTERY_QUIRK_PERCENT.
                bool percentQuirk = c.vid == 0x05AC && val <= 100;
                if (percentQuirk) pct = (int)val;
                else if (v.LogicalMax > v.LogicalMin) pct = Clamp100((int)(((LONG)val - v.LogicalMin) * 100 / (v.LogicalMax - v.LogicalMin)));
                else if (val <= 100) pct = (int)val;
            }
            if (openFailed) break;
            if (pct >= 0) break;
        }
        HidD_FreePreparsedData(pp);
        CloseHandle(h);
        if (pct < 0) continue;
        DeviceStatus s;
        s.name = HidProduct(c);
        if (s.name.empty()) s.name = L"Wireless device";
        s.identity = ContainerOf(c.path);
        if (s.identity == L"{00000000-0000-0000-FFFF-FFFFFFFFFFFF}") s.identity.clear();
        s.key = L"hid:" + Hex4(c.vid) + L":" + Hex4(c.pid);
        auto bt = std::find_if(ctx.out.begin(),ctx.out.end(),[&](const auto& other){
            return other.candidate && other.key == L"bt:" + s.identity;
        });
        if (bt != ctx.out.end()) {
            s.key=bt->key;
            s.identity=bt->identity;
            ctx.out.erase(bt);
        }
        s.via = L"HID";
        s.kind = KindFromCollections(ctx.colls, c.vid, c.pid);
        if (s.kind == DeviceKind::Other) s.kind = GuessKind(s.name);
        s.percent = pct;
        ctx.Add(s, c.vid, c.pid);
    }
}

void PollBluetooth(PollContext& ctx) {
    HDEVINFO di = SetupDiGetClassDevsW(nullptr, nullptr, nullptr, DIGCF_ALLCLASSES | DIGCF_PRESENT);
    if (di == INVALID_HANDLE_VALUE) return;

    struct Found { int pct; std::wstring name; bool connected; };
    std::map<std::wstring, std::wstring> containerName;  // container id -> name of the main BT device node
    std::map<std::wstring, UINT32> containerCod;         // container id -> class of device
    std::map<std::wstring, std::wstring> containerCat;   // container id -> device container category
    std::map<std::wstring, bool> containerConn;          // container id -> main BT device node connected
    std::map<std::wstring, Found> battery;
    std::map<std::wstring,std::wstring> addresses;
    std::set<std::wstring> le;
    SP_DEVINFO_DATA dd{ sizeof(dd) };
    for (DWORD i = 0; SetupDiEnumDeviceInfo(di, i, &dd); i++) {
        wchar_t inst[512];
        if (!SetupDiGetDeviceInstanceIdW(di, &dd, inst, 512, nullptr)) continue;
        if (wcsncmp(inst, L"BTHENUM\\", 8) && wcsncmp(inst, L"BTHLE\\", 6) && wcsncmp(inst, L"BTHLEDEVICE\\", 12)) continue;

        GUID container{};
        DEVPROPTYPE t;
        std::wstring cid = inst;
        if (SetupDiGetDevicePropertyW(di, &dd, &DEVPKEY_Device_ContainerId, &t, (PBYTE)&container, sizeof(container), nullptr, 0)) {
            wchar_t g[64];
            StringFromGUID2(container, g, 64);
            cid = g;
        }
        std::wstring name = StrProp(di, &dd, DEVPKEY_Device_FriendlyName);
        if (name.empty()) name = StrProp(di, &dd, DEVPKEY_Device_DeviceDesc);
        if (!wcsncmp(inst, L"BTHENUM\\DEV_", 12) || !wcsncmp(inst, L"BTHLE\\DEV_", 10)) {
            containerName[cid] = name;
            const bool isLe = !wcsncmp(inst, L"BTHLE\\DEV_", 10);
            if (isLe) le.insert(cid);
            std::wstring addr = std::wstring(inst + (isLe ? 10 : 12)).substr(0,12);
            std::transform(addr.begin(),addr.end(),addr.begin(),towupper);
            if (addr.size() == 12 && addr.find_first_not_of(L"0123456789abcdefABCDEF") == std::wstring::npos)
                addresses[cid] = L"mac:" + addr;
            UINT32 cod = 0;
            if (SetupDiGetDevicePropertyW(di, &dd, &kClassOfDevice, &t, (PBYTE)&cod, sizeof(cod), nullptr, 0) && t == DEVPROP_TYPE_UINT32)
                containerCod[cid] = cod;
            std::wstring cat = FirstStringProp(di, &dd, DEVPKEY_DeviceContainer_Category);
            if (!cat.empty()) containerCat[cid] = cat;
            DEVPROP_BOOLEAN conn;
            if (SetupDiGetDevicePropertyW(di, &dd, &kIsConnected, &t, (PBYTE)&conn, sizeof(conn), nullptr, 0) &&
                t == DEVPROP_TYPE_BOOLEAN)
                containerConn[cid] = conn != DEVPROP_FALSE;
        }

        BYTE pct = 0;
        if (!SetupDiGetDevicePropertyW(di, &dd, &kBtBattery, &t, &pct, sizeof(pct), nullptr, 0) || t != DEVPROP_TYPE_BYTE) continue;
        // The service node's own connected flag is only a fallback: headphones keep their level on the
        // Hands-Free node, which reads as disconnected while audio runs over A2DP. The main device node
        // decides below when there is one.
        DEVPROP_BOOLEAN conn = DEVPROP_TRUE;
        if (!SetupDiGetDevicePropertyW(di, &dd, &kIsConnected, &t, (PBYTE)&conn, sizeof(conn), nullptr, 0) ||
            t != DEVPROP_TYPE_BOOLEAN)
            conn = DEVPROP_TRUE;
        ULONG st = 0, prob = 0;
        if (CM_Get_DevNode_Status(&st, &prob, dd.DevInst, 0) == CR_SUCCESS && (st & DN_HAS_PROBLEM)) continue;
        if (pct > 100) continue;
        auto prev = battery.find(cid);
        if (prev != battery.end() && prev->second.connected && conn == DEVPROP_FALSE) continue;  // prefer a live node
        battery[cid] = { pct, StripServiceSuffix(name), conn != DEVPROP_FALSE };
    }
    SetupDiDestroyDeviceInfoList(di);

    // Physical devices a driver above already reported over a HID interface on the Bluetooth link
    // itself (e.g. Logitech HID++ names the LIFT "Logitech LIFT VERTICAL ERGONOMIC MOUSE" while
    // Bluetooth calls it "LIFT", so the name check below misses it).
    std::set<std::wstring> reported;
    std::map<std::wstring, std::pair<USHORT, USHORT>> hidIds;  // container id -> HID vid/pid on that device
    std::map<std::pair<USHORT,USHORT>,std::set<std::wstring>> containers;
    for (const auto& c : ctx.colls) {
        std::wstring cont = HidContainer(c.path);
        if (cont.empty() || cont == L"{00000000-0000-0000-FFFF-FFFFFFFFFFFF}") continue;
        containers[{c.vid,c.pid}].insert(cont);
        hidIds[cont] = { c.vid, c.pid };
        if (ctx.IsClaimed(c.vid, c.pid)) reported.insert(cont);
    }

    // Only one logical endpoint on one physical interface can inherit the
    // container identity. Never give multiple receiver children a shared ID.
    for (auto& s : ctx.out) {
        const auto& ids = containers[{s.vid,s.pid}];
        if (ids.size() != 1 || !s.pid || !s.identity.empty()) continue;
        if (std::count_if(ctx.out.begin(),ctx.out.end(),[&](const auto& other){
            return other.vid == s.vid && other.pid == s.pid;
        }) != 1) continue;
        const auto& id = *ids.begin();
        s.identity = addresses.count(id) ? addresses.at(id) : id;
    }
    std::set<std::wstring> wanted;
    for (const auto& cid : le)
        if (containerConn[cid] && !battery.count(cid) && !reported.count(cid)) wanted.insert(cid);
    const auto direct = ReadBleLevels(wanted);
    for (const auto& [cid,pct] : direct) battery[cid] = {pct,containerName[cid],true};
    for (const auto& [cid,name] : containerName)
        if (!battery.count(cid)) battery[cid] = {-1,name,false};
    for (auto& [cid, f] : battery) {
        if (reported.count(cid)) continue;
        auto mc = containerConn.find(cid);
        const bool online = mc != containerConn.end() ? mc->second : f.connected;
        DeviceStatus s;
        s.key = L"bt:" + cid;
        auto it = containerName.find(cid);
        s.name = (it != containerName.end() && !it->second.empty()) ? it->second : f.name;
        if (s.name.empty()) s.name = L"Bluetooth device";
        s.identity = addresses.count(cid) ? addresses.at(cid) : cid;
        // Two independently paired devices may have the same marketing name.
        if (std::any_of(ctx.out.begin(),ctx.out.end(),[&](const auto& other) {
            return other.connected && other.percent >= 0 && other.via.starts_with(L"Bluetooth") &&
                   (other.identity == s.identity || (other.identity.empty() && other.name == s.name));
        })) continue;
        s.via = direct.count(cid) ? L"BLE GATT" : L"Bluetooth";
        s.connected = online;
        s.percent = online ? f.pct : -1;
        s.candidate = s.percent < 0;
        auto cod = containerCod.find(cid);
        s.kind = cod != containerCod.end() ? KindFromClassOfDevice(cod->second) : DeviceKind::Other;
        if (s.kind == DeviceKind::Other) {
            auto cat = containerCat.find(cid);
            if (cat != containerCat.end()) s.kind = KindFromCategory(cat->second);
        }
        // Bluetooth LE devices have no class of device; their HID collections tell a mouse from a keyboard.
        auto ids = hidIds.find(cid);
        if (ids != hidIds.end()) s.vid = ids->second.first;
        if (s.kind == DeviceKind::Other && ids != hidIds.end()) s.kind = KindFromBleIds(ids->second.first, ids->second.second);
        if (s.kind == DeviceKind::Other && ids != hidIds.end()) s.kind = KindFromCollections(ctx.colls, ids->second.first, ids->second.second);
        if (s.kind == DeviceKind::Other) s.kind = GuessKind(s.name);
        ctx.out.push_back(s);
        if (!s.candidate) ctx.btContainers.insert(cid);
    }
}

// On-demand inventory only. No speculative vendor commands for unknown devices.
void AddHidCandidates(PollContext& ctx) {
    std::set<std::wstring> seen;
    for (const auto& c : ctx.colls) {
        if (!c.vid || !c.pid || ctx.IsClaimed(c.vid,c.pid)) continue;
        auto cid = ContainerOf(c.path);
        if (cid.empty() || cid == L"{00000000-0000-0000-FFFF-FFFFFFFFFFFF}" || !seen.insert(cid).second) continue;
        if (std::any_of(ctx.out.begin(),ctx.out.end(),[&](const auto& d){
            return d.key == L"bt:" + cid || d.identity == cid;
        })) continue;
        DeviceStatus s;
        s.name = HidProduct(c);
        if (s.name.empty()) continue;
        s.key = L"usb:" + cid;
        s.identity = cid;
        s.kind = KindFromCollections(ctx.colls,c.vid,c.pid);
        s.via = L"USB HID " + Hex4(c.vid) + L":" + Hex4(c.pid);
        s.candidate = true;
        ctx.out.push_back(s);
    }
}

// Inventory is requested only by the manager/CLI. Windows may retain several
// devnodes for a single receiver that has been moved between USB ports.
void AddPastReceivers(PollContext& ctx) {
    HDEVINFO di=SetupDiGetClassDevsW(nullptr,L"USB",nullptr,DIGCF_ALLCLASSES);
    if (di==INVALID_HANDLE_VALUE) return;
    std::set<std::wstring> seen;
    SP_DEVINFO_DATA dev{sizeof(dev)};
    for (DWORD i=0;SetupDiEnumDeviceInfo(di,i,&dev);++i) {
        wchar_t inst[512]{};
        if (!SetupDiGetDeviceInstanceIdW(di,&dev,inst,512,nullptr) || wcsstr(inst,L"&MI_")) continue;
        unsigned vid=0,pid=0;
        if (swscanf(inst,L"USB\\VID_%4x&PID_%4x",&vid,&pid)!=2) continue;
        if (std::any_of(ctx.colls.begin(),ctx.colls.end(),[&](const HidColl& c){
            return c.vid==vid && c.pid==pid;
        })) continue;
        auto name=StrProp(di,&dev,DEVPKEY_Device_BusReportedDeviceDesc);
        auto lower=name;
        std::transform(lower.begin(),lower.end(),lower.begin(),towlower);
        bool relevant=false;
        for (auto token:{L"receiver",L"dongle",L"2.4g",L"2.4 g",L"keyboard",L"wireless mouse",L"接收器",L"键盘"})
            if (lower.find(token)!=std::wstring::npos) relevant=true;
        if (!relevant) continue;
        const auto pair=Hex4(USHORT(vid))+L":"+Hex4(USHORT(pid));
        if (!seen.insert(pair+L":"+name).second) continue;
        DeviceStatus s;
        s.name=name;
        s.via=L"USB HID "+pair;
        s.connected=false;
        s.candidate=true;
        s.kind=GuessKind(name);
        if (vid==0x0C45 && pid==0xFEFE && lower.starts_with(L"aula")) {
            s.kind=DeviceKind::Keyboard;
            s.key=L"sonix:"+pair;
        } else {
            GUID cid{};
            DEVPROPTYPE type=0;
            if (!SetupDiGetDevicePropertyW(di,&dev,&DEVPKEY_Device_ContainerId,&type,
                    (PBYTE)&cid,sizeof(cid),nullptr,0) || type!=DEVPROP_TYPE_GUID) continue;
            wchar_t id[64]{};
            StringFromGUID2(cid,id,64);
            s.identity=id;
            s.key=L"usb:"+s.identity;
        }
        ctx.out.push_back(s);
    }
    SetupDiDestroyDeviceInfoList(di);
}
