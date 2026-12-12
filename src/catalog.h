#pragma once
#include "devices.h"
#include <algorithm>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace library {
using Key = std::wstring;
struct Card {
    Key name, alias, via;
    DeviceKind kind = DeviceKind::Other;
    int last = -1;
    long long at = 0;
    std::set<Key> routes, identities;
    Key title() const { return alias.empty() ? name : alias; }
};
inline bool live(const DeviceStatus& s) {
    return s.connected && !s.asleep && s.percent >= 0 && s.percent <= 100;
}
inline int rank(const DeviceStatus& s) {
    if (!live(s)) return s.connected ? 1 : 0;
    return s.via == L"USB cable" ? 5 : s.via == L"Bluetooth" ? 2 : s.via == L"BLE GATT" ? 3 : 4;
}
struct Catalog {
    std::map<Key,Card> saved;
    std::set<Key> ignored;
    std::map<Key,DeviceStatus> available;
    Key owner(const DeviceStatus& s) const {
        for (const auto& [key,c] : saved)
            if (c.routes.count(s.key)) return key;
        if (!s.identity.empty())
            for (const auto& [key,c] : saved)
                if (c.identities.count(s.identity)) return key;
        return s.key;
    }
    void remember(const Key& key, const DeviceStatus& s, long long now) {
        auto& card = saved[key];
        card.routes.insert(s.key);
        if (!s.identity.empty()) card.identities.insert(s.identity);
        if (card.name.empty()) card.name = s.name;
        if (s.kind != DeviceKind::Other) card.kind = s.kind;
        if (card.via.empty() || live(s)) card.via = s.via;
        if (live(s)) { card.last = s.percent; card.at = now; }
    }
    std::vector<DeviceStatus> scan(const std::vector<DeviceStatus>& rows, long long now) {
        available.clear();
        std::map<Key,DeviceStatus> best;
        // Bind real readings before inventory-only entries. Never merge on display name.
        for (bool candidates : {false,true}) for (const auto& s : rows) {
            if (s.key.empty() || s.candidate != candidates) continue;
            const Key key = owner(s);
            if (ignored.count(s.key) || (s.candidate && !saved.count(key))) {
                available[s.key] = s;
                continue;
            }
            auto& c = saved[key];
            c.routes.insert(s.key);
            if (!s.identity.empty()) c.identities.insert(s.identity);
            if (!best.count(key) || rank(s) > rank(best[key])) best[key] = s;
        }
        std::vector<DeviceStatus> result;
        for (auto& [key,s] : best) {
            remember(key,s,now);
            s.key = key;
            s.name = saved[key].title();
            result.push_back(s);
        }
        return result;
    }
    void forget(const Key& key) {
        if (!saved.count(key)) return;
        for (auto& route : saved.at(key).routes) ignored.insert(route);
        saved.erase(key);
    }
    void link(const Key& target, const Key& source) {
        if (target == source || !saved.count(target) || !saved.count(source)) return;
        auto& a = saved.at(target);
        const auto& b = saved.at(source);
        a.routes.insert(b.routes.begin(),b.routes.end());
        a.identities.insert(b.identities.begin(),b.identities.end());
        if (b.at > a.at) { a.at=b.at; a.last=b.last; a.via=b.via; }
        if (a.kind == DeviceKind::Other) a.kind = b.kind;
        saved.erase(source);
    }
    // A single REG_MULTI_SZ value is replaced atomically. Each field starts with
    // a tag, so an empty alias cannot terminate the list or escape a record.
    Key encode() const {
        Key data;
        auto field = [&](wchar_t tag,const Key& v){ data += tag; data += v; data += L'\0'; };
        field(L'V',L"1");
        for (const auto& [key,c] : saved) {
            field(L'K',key); field(L'N',c.name); field(L'A',c.alias); field(L'T',c.via);
            field(L'D',std::to_wstring((int)c.kind)); field(L'P',std::to_wstring(c.last));
            field(L'S',std::to_wstring(c.at));
            for (auto& r : c.routes) field(L'R',r);
            for (auto& id : c.identities) field(L'I',id);
        }
        for (auto& r : ignored) field(L'X',r);
        data += L'\0';
        return data;
    }
    bool decode(const Key& data) {
        if (data.size()<4 || data.substr(0,2)!=L"V1" || data[2] || data.back()) return false;
        Catalog loaded;
        Card* c = nullptr;
        for (size_t pos=3; pos<data.size() && data[pos];) {
            size_t end=data.find(L'\0',pos);
            if (end==Key::npos) return false;
            wchar_t tag=data[pos];
            auto v=data.substr(pos+1,end-pos-1);
            pos=end+1;
            if (tag==L'K' && !v.empty()) { c=&loaded.saved[v]; c->routes.insert(v); }
            else if (tag==L'X') loaded.ignored.insert(v);
            else if (c) switch(tag) {
                case L'N': c->name=v; break;
                case L'A': c->alias=v; break;
                case L'T': c->via=v; break;
                case L'D': c->kind=DeviceKind(std::clamp(wcstol(v.c_str(),nullptr,10),0L,(long)DeviceKind::Phone)); break;
                case L'P': c->last=(int)std::clamp(wcstol(v.c_str(),nullptr,10),-1L,100L); break;
                case L'S': c->at=wcstoll(v.c_str(),nullptr,10); break;
                case L'R': c->routes.insert(v); break;
                case L'I': c->identities.insert(v); break;
            }
        }
        *this=std::move(loaded);
        return true;
    }
};
}
