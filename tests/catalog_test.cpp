#include "../src/catalog.h"
#include <cassert>
using namespace library;
int main() {
    Catalog db;
    DeviceStatus bt;
    bt.key=L"bt:1"; bt.name=L"Same name"; bt.via=L"Bluetooth"; bt.identity=L"mac:1";
    bt.connected=false; bt.candidate=true;
    assert(db.scan({bt},1).empty() && db.available.size()==1);
    db.remember(bt.key,bt,1);
    assert(db.scan({bt},2).size()==1 && db.saved.at(bt.key).last==-1);
    bt.connected=true; bt.percent=40; bt.candidate=false;
    db.scan({bt},3);
    auto usb=bt; usb.key=L"usb:1"; usb.percent=65; usb.via=L"USB cable";
    auto other=bt; other.key=L"bt:2"; other.identity=L"mac:2";
    assert(db.scan({bt,usb,other},4).size()==2);
    assert(db.saved.at(bt.key).last==65);
    db.saved.at(bt.key).alias=L"my keyboard";
    Catalog copy;
    assert(copy.decode(db.encode()) && copy.encode()==db.encode());
    auto result=copy.scan({usb},5);
    assert(result.size()==1 && result[0].name==L"my keyboard");
    usb.connected=false;
    copy.scan({usb},6);
    assert(copy.saved.at(bt.key).at==5 && copy.saved.at(bt.key).last==65);
    copy.link(bt.key,other.key);
    assert(copy.saved.size()==1 && copy.owner(other)==bt.key);
    copy.forget(bt.key);
    assert(copy.scan({bt,other},7).empty() && copy.available.size()==2);
    assert(!copy.decode(L"bad"));
}
