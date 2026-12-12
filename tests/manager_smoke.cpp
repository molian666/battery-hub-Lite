#include "../src/main.cpp"
#include <cassert>
int main(){
    g_demo=true;
    g_inst=GetModuleHandleW(nullptr);
    g_refreshEvt=CreateEventW(nullptr,FALSE,FALSE,nullptr);
    i18n::Init();
    DeviceStatus d;
    d.key=L"bt:sample"; d.name=L"Sample"; d.connected=false; d.candidate=true;
    g_catalog.scan({d},1);
    auto w=CreateDialogParamW(g_inst,MAKEINTRESOURCEW(101),nullptr,manager::proc,0);
    assert(w && g_manager==w);
    assert(manager::send(manager::LIST,LB_GETCOUNT)==1);
    SendMessageW(w,WM_COMMAND,manager::SAVE,0);
    assert(g_catalog.saved.size()==1);
    assert(manager::send(manager::LIST,LB_GETCOUNT)==1);
    SendMessageW(w,WM_COMMAND,manager::NEW_CARD,0);
    SetDlgItemTextW(w,manager::NAME,L"Example");
    SendMessageW(w,WM_COMMAND,manager::SAVE,0);
    assert(g_catalog.saved.size()==2);
    SetDlgItemTextW(w,manager::NAME,L"Renamed");
    SendMessageW(w,WM_COMMAND,manager::SAVE,0);
    assert(g_catalog.saved.at(manager::selected).title()==L"Renamed");
    SendMessageW(w,WM_CLOSE,0,0);
    assert(!g_manager && !g_inventory.load());
    // Reopening the manager must not leak the fonts, brushes, or meter bitmap.
    auto count=GetGuiResources(GetCurrentProcess(),GR_GDIOBJECTS);
    for (int i=0;i<20;i++) {
        w=CreateDialogParamW(g_inst,MAKEINTRESOURCEW(101),nullptr,manager::proc,0);
        assert(w && g_manager==w);
        HDC dc=GetDC(w), mem=CreateCompatibleDC(dc);
        auto bmp=CreateCompatibleBitmap(dc,640,240);
        auto old=SelectObject(mem,bmp);
        SendMessageW(w,WM_PRINTCLIENT,(WPARAM)mem,PRF_CLIENT|PRF_CHILDREN);
        SendMessageW(GetDlgItem(w,116),WM_PRINTCLIENT,(WPARAM)mem,PRF_CLIENT);
        SelectObject(mem,old); DeleteObject(bmp); DeleteDC(mem); ReleaseDC(w,dc);
        DestroyWindow(w);
    }
    const auto after=GetGuiResources(GetCurrentProcess(),GR_GDIOBJECTS);
    printf("GDI objects before/after: %lu/%lu\n",count,after);
    assert(after<=count+3);
    puts("manager OK");
}
