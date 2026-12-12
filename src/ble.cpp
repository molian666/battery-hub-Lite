// Standard BLE Battery Service. Called on the polling thread, never from the UI.
#include <windows.h>
#include <setupapi.h>
#include <initguid.h>
#include <bluetoothleapis.h>
#include <devpkey.h>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace {
bool Matches(const BTH_LE_UUID& id, USHORT number) {
    const GUID full{number,0,0x1000,{0x80,0,0,0x80,0x5f,0x9b,0x34,0xfb}};
    return id.IsShortUuid ? id.Value.ShortUuid == number : IsEqualGUID(id.Value.LongUuid,full);
}

int ReadBattery(HANDLE device) {
    USHORT n = 0;
    BluetoothGATTGetServices(device,0,nullptr,&n,0);
    if (!n || n > 256) return -1;
    std::vector<BTH_LE_GATT_SERVICE> services(n);
    if (FAILED(BluetoothGATTGetServices(device,n,services.data(),&n,0))) return -1;
    for (auto& service : services) {
        if (!Matches(service.ServiceUuid,0x180F)) continue;
        USHORT count = 0;
        BluetoothGATTGetCharacteristics(device,&service,0,nullptr,&count,0);
        if (!count || count > 256) continue;
        std::vector<BTH_LE_GATT_CHARACTERISTIC> chars(count);
        if (FAILED(BluetoothGATTGetCharacteristics(device,&service,count,chars.data(),&count,0))) continue;
        for (auto& ch : chars) {
            if (!ch.IsReadable || !Matches(ch.CharacteristicUuid,0x2A19)) continue;
            BTH_LE_GATT_CHARACTERISTIC_VALUE value{};
            USHORT size = 0;
            if (SUCCEEDED(BluetoothGATTGetCharacteristicValue(device,&ch,sizeof(value),&value,&size,
                    BLUETOOTH_GATT_FLAG_FORCE_READ_FROM_DEVICE)) &&
                value.DataSize == 1 && value.Data[0] <= 100) return value.Data[0];
        }
    }
    return -1;
}
}

std::map<std::wstring,int> ReadBleLevels(const std::set<std::wstring>& wanted) {
    std::map<std::wstring,int> levels;
    if (wanted.empty()) return levels;
    const GUID& id = GUID_BLUETOOTHLE_DEVICE_INTERFACE;
    auto di = SetupDiGetClassDevsW(&id,nullptr,nullptr,DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (di == INVALID_HANDLE_VALUE) return levels;
    SP_DEVICE_INTERFACE_DATA iface{sizeof(iface)};
    for (DWORD i=0; SetupDiEnumDeviceInterfaces(di,nullptr,&id,i,&iface); ++i) {
        SP_DEVINFO_DATA info{sizeof(info)};
        DWORD bytes = 0;
        SetupDiGetDeviceInterfaceDetailW(di,&iface,nullptr,0,&bytes,&info);
        if (bytes < sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W) || bytes > 65536) continue;
        GUID container{};
        DEVPROPTYPE type;
        if (!SetupDiGetDevicePropertyW(di,&info,&DEVPKEY_Device_ContainerId,&type,
            (PBYTE)&container,sizeof(container),nullptr,0) || type != DEVPROP_TYPE_GUID) continue;
        wchar_t key[64]{};
        StringFromGUID2(container,key,64);
        if (!wanted.count(key) || levels.count(key)) continue;
        std::vector<BYTE> buf(bytes);
        auto detail = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(buf.data());
        detail->cbSize = sizeof(*detail);
        if (!SetupDiGetDeviceInterfaceDetailW(di,&iface,detail,bytes,nullptr,nullptr)) continue;
        HANDLE h = CreateFileW(detail->DevicePath,GENERIC_READ,FILE_SHARE_READ | FILE_SHARE_WRITE,
                               nullptr,OPEN_EXISTING,0,nullptr);
        if (h == INVALID_HANDLE_VALUE) continue;
        const int level = ReadBattery(h);
        CloseHandle(h);
        if (level >= 0) levels[key] = level;
    }
    SetupDiDestroyDeviceInfoList(di);
    return levels;
}
