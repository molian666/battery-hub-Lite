// Included by main.cpp. All catalog/UI operations run on the message thread.
// Only the atomic inventory flag is shared with the device reader.
namespace manager {
enum { SCAN=101, PAIR, LIST, DETAIL, NAME_LABEL, NAME, SAVE, REMOVE, LINK_LABEL,
       TARGET, LINK, UNLINK, HELP, NEW_CARD, VISIBLE };
using Key=std::wstring;
std::vector<Key> rows, targets;
Key selected;
bool creating = false;
LRESULT send(int id,UINT msg,WPARAM w=0,LPARAM l=0) {
    return SendDlgItemMessageW(g_manager,id,msg,w,l);
}
void enable(int id,bool on) { EnableWindow(GetDlgItem(g_manager,id),on); }
void text(int id,const Key& value) { SetDlgItemTextW(g_manager,id,value.c_str()); }

#include "manager_style.inc"

void inventory() {
    g_inventory.store(g_manager != nullptr);
}
void details(bool reset) {
    const bool saved = g_catalog.saved.count(selected);
    const bool found = g_catalog.available.count(selected);
    const bool valid = saved || found || creating;
    enable(NAME,valid);
    enable(SAVE,valid);
    enable(REMOVE,saved);
    enable(VISIBLE,saved);
    enable(UNLINK,saved && g_catalog.saved.at(selected).routes.size()>1);
    text(SAVE,T(saved ? L"Save" : L"Add"));
    CheckDlgButton(g_manager,VISIBLE,saved && !IsHidden(selected) ? BST_CHECKED : BST_UNCHECKED);
    InvalidateRect(GetDlgItem(g_manager,116),nullptr,TRUE);
    Key name, info;
    if (saved) {
        const auto& c=g_catalog.saved.at(selected);
        name=c.title();
        info=c.alias.empty() ? Key{} : c.name;
        if (c.at > 0) {
            std::time_t stamp=c.at;
            std::tm tm{};
            wchar_t when[32]{};
            if (!localtime_s(&tm,&stamp) && wcsftime(when,32,L"%Y-%m-%d %H:%M",&tm))
                info+=(info.empty()?L"":L"    ·    ")+Key(T(L"Last reading"))+L" "+when;
        }
        if (info.empty()) info=T(L"No live battery level");
    } else if (found) {
        const auto& s=g_catalog.available.at(selected);
        name=s.name;
        info=T(L"Available");
        if (s.percent<0) info+=L"    ·    "+Key(T(L"No live battery level"));
    } else info=T(creating ? L"Enter a name, then link a detected connection to this device." : L"Scanning for devices...");
    text(DETAIL,info);
    if (reset) text(NAME,name);
    if (!reset && send(TARGET,CB_GETDROPPEDSTATE)) return;
    const auto old=send(TARGET,CB_GETCURSEL);
    Key previous=old>=0 && size_t(old)<targets.size()?targets[old]:Key{};
    send(TARGET,CB_RESETCONTENT);
    targets.clear();
    int current=-1;
    for (auto& [key,c]:g_catalog.saved) if (key!=selected) {
        if (key==previous) current=int(targets.size());
        targets.push_back(key);
        send(TARGET,CB_ADDSTRING,0,(LPARAM)c.title().c_str());
    }
    const bool canLink=(found || saved) && !targets.empty();
    enable(TARGET,canLink);
    enable(LINK,canLink);
    send(TARGET,CB_SETCURSEL,current>=0?current:0);
}
void refresh(bool force) {
    if (!g_manager || (creating && !force)) return;
    auto before=selected;
    const auto top=send(LIST,LB_GETTOPINDEX);
    send(LIST,WM_SETREDRAW,FALSE);
    send(LIST,LB_RESETCONTENT);
    rows.clear();
    int current=-1;
    auto add=[&](const Key& key,const Key& label) {
        if (selected==key) current=int(rows.size());
        rows.push_back(key);
        send(LIST,LB_ADDSTRING,0,(LPARAM)label.c_str());
    };
    for (auto& [key,c]:g_catalog.saved) {
        auto it=g_entries.find(key);
        Key status=T(L"off / not connected");
        Key via=c.via;
        if (it!=g_entries.end()) {
            status=StatusText(it->second);
            via=it->second.st.via;
        }
        add(key,Key(T(L"Saved"))+L"    "+c.title()+L"    ·    "+T(via)+L"    ·    "+status);
    }
    for (auto& [key,s]:g_catalog.available)
        add(key,Key(T(L"Available"))+L"    "+s.name+L"    ·    "+T(s.via)+L"    ·    "+
            (library::live(s)?std::to_wstring(s.percent)+L"%":T(s.connected?L"No live battery level":L"off / not connected")));
    if (current<0 && !rows.empty()) current=0;
    selected=current<0?Key{}:rows[current];
    send(LIST,LB_SETCURSEL,current);
    if (!force && top>=0) send(LIST,LB_SETTOPINDEX,top);
    send(LIST,WM_SETREDRAW,TRUE);
    InvalidateRect(GetDlgItem(g_manager,100),nullptr,TRUE);
    InvalidateRect(GetDlgItem(g_manager,LIST),nullptr,TRUE);
    details(force || before!=selected);
}
void dropEntry(const Key& key,bool erasePreferences=true) {
    auto it=g_entries.find(key);
    if (it!=g_entries.end()) {
        if (it->second.added) TrayDelete(it->second.uid);
        if (it->second.icon) DestroyIcon(it->second.icon);
        g_entries.erase(it);
    }
    if (!erasePreferences) return;
    if (g_hidden.erase(key)) SaveHidden();
    std::erase(g_order,key);
    SaveOrder();
    RegDeleteKeyValueW(HKEY_CURRENT_USER,kSettingsKey,(L"Color."+key).c_str());
}
void addDetected() {
    if (!g_catalog.available.count(selected)) return;
    const auto& s=g_catalog.available.at(selected);
    g_catalog.ignored.erase(selected);
    g_catalog.remember(selected,s,std::time(nullptr));
    g_catalog.available.erase(selected);
}
void commit() {
    creating=false;
    inventory();
    // Request fresh readings after an edit. Never stamp cached data as live.
    SaveCatalog();
    refresh(true);
    SetEvent(g_refreshEvt);
}
INT_PTR CALLBACK proc(HWND h,UINT msg,WPARAM wp,LPARAM lp) {
    if (auto handled=style::handle(h,msg,wp,lp)) return handled;
    if (msg==WM_INITDIALOG) {
        g_manager=h;
        style::init(h);
        SetWindowTextW(h,(Key(L"battery-hub-Lite  ·  ")+T(L"Device manager")).c_str());
        for(int i:{100,101,102,105,108,109,111,112,113,114,115,2}) {
            wchar_t value[256]{};
            GetDlgItemTextW(h,i,value,256);
            text(i,T(value));
        }
        send(NAME,EM_SETLIMITTEXT,80);
        inventory();
        refresh(true);
        SetEvent(g_refreshEvt);
        return TRUE;
    }
    if (msg==WM_DESTROY) {
        style::release();
        g_manager=nullptr;
        creating=false;
        std::vector<Key>().swap(rows); std::vector<Key>().swap(targets); selected.clear();
        inventory();
        return TRUE;
    }
    if (msg==WM_CLOSE) { DestroyWindow(h); return TRUE; }
    if (msg!=WM_COMMAND) return FALSE;
    switch (LOWORD(wp)) {
        case IDCANCEL: DestroyWindow(h); break;
        case SCAN:
            creating=false;
            text(DETAIL,T(L"Scanning for devices..."));
            SetEvent(g_refreshEvt);
            break;
        case PAIR: ShellExecuteW(h,L"open",L"ms-settings:bluetooth",nullptr,nullptr,SW_SHOWNORMAL); break;
        case LIST: {
            if (HIWORD(wp)!=LBN_SELCHANGE) break;
            auto i=send(LIST,LB_GETCURSEL);
            if (i>=0 && size_t(i)<rows.size()) { creating=false; selected=rows[i]; details(true); }
            break;
        }
        case NEW_CARD:
            creating=true; selected.clear(); send(LIST,LB_SETCURSEL,-1);
            details(true); SetFocus(GetDlgItem(h,NAME)); break;
        case IDOK:
        case SAVE: {
            wchar_t name[81]{};
            GetDlgItemTextW(h,NAME,name,81);
            if (!name[0] || (!creating && selected.empty())) break;
            if (creating) {
                GUID guid{};
                if (FAILED(CoCreateGuid(&guid))) break;
                wchar_t id[64]{};
                StringFromGUID2(guid,id,64);
                selected=Key(L"manual:")+id;
                auto& c=g_catalog.saved[selected];
                c.name=name; c.via=L"Not linked"; c.routes.insert(selected);
            } else addDetected();
            if (!g_catalog.saved.count(selected)) break;
            auto& c=g_catalog.saved[selected];
            c.alias=c.name==name?L"":name;
            if (g_entries.count(selected)) {
                auto& e=g_entries.at(selected);
                e.st.name=c.title(); ApplyEntry(e); UpdateWidget();
            }
            commit();
            break;
        }
        case REMOVE: {
            const Key key=selected;
            if (!g_catalog.saved.count(key)) break;
            if (MessageBoxW(h,T(L"Remove this saved device and its last reading? You can add it again after a scan."),
                kAppName,MB_YESNO|MB_DEFBUTTON2|MB_ICONQUESTION)!=IDYES) break;
            g_catalog.forget(key); dropEntry(key); UpdateWidget(); UpdatePlaceholder(); commit(); break;
        }
        case LINK: {
            auto n=send(TARGET,CB_GETCURSEL);
            if (n<0 || size_t(n)>=targets.size()) break;
            Key target=targets[n],source=selected;
            if (!g_catalog.saved.count(target)) break;
            if (MessageBoxW(h,T(L"Combine these connections under the selected target name?"),
                    kAppName,MB_YESNO|MB_ICONQUESTION)!=IDYES || selected!=source) break;
            addDetected();
            if (!g_catalog.saved.count(source)) break;
            g_catalog.link(target,source);
            dropEntry(source); selected=target; UpdatePlaceholder(); UpdateWidget(); commit(); break;
        }
        case UNLINK: {
            if (!g_catalog.saved.count(selected)) break;
            auto& c=g_catalog.saved[selected];
            c.routes={selected}; c.identities.clear();
            if (selected.starts_with(L"manual:")) { c.via=L"Not linked"; c.last=-1; c.at=0; }
            dropEntry(selected,false); UpdateWidget(); UpdatePlaceholder(); commit(); break;
        }
        case VISIBLE: if (g_catalog.saved.count(selected)) ToggleHidden(selected); break;
        default: return FALSE;
    }
    return TRUE;
}
}
void UpdateManager(bool force) { manager::refresh(force); }
void OpenManager() {
    if (!g_manager) CreateDialogParamW(g_inst,MAKEINTRESOURCEW(101),g_hwnd,manager::proc,0);
    if (g_manager) { ShowWindow(g_manager,SW_SHOWNORMAL); SetForegroundWindow(g_manager); }
}
