// All resources below have the lifetime of a single manager dialog.
namespace style {
constexpr COLORREF page=RGB(236,239,240), sheet=RGB(255,255,255), ink=RGB(26,28,30),
    muted=RGB(86,98,103), green=RGB(6,121,91), mint=RGB(223,247,238),
    edge=RGB(210,219,220), red=RGB(184,47,44), amber=RGB(155,92,0);
enum Face { BODY, STRONG, SMALL, TITLE, NUMBER, SYMBOL, FACE_COUNT };
HFONT fonts[FACE_COUNT]{};
HBRUSH paper{},panel{};
int dpi=96;
bool contrast=false;
int px(int v) { return MulDiv(v,dpi,96); }
void release() {
    for (auto& f:fonts) { if (f) DeleteObject(f); f=nullptr; }
    if (paper) DeleteObject(paper);
    if (panel) DeleteObject(panel);
    panel=paper=nullptr;
}
void init(HWND h) {
    dpi=GetDpiForWindow(h);
    HIGHCONTRASTW hc{sizeof(hc)};
    contrast=SystemParametersInfoW(SPI_GETHIGHCONTRAST,sizeof(hc),&hc,0) && (hc.dwFlags&HCF_HIGHCONTRASTON);
    paper=CreateSolidBrush(page); panel=CreateSolidBrush(sheet);
    const int heights[]={14,15,13,19,23,22};
    for (int i=0;i<FACE_COUNT;++i) {
        const int weight=(i==STRONG||i==TITLE||i==NUMBER)?600:400;
        fonts[i]=CreateFontW(-px(heights[i]),0,0,0,weight,0,0,0,DEFAULT_CHARSET,0,0,
            CLEARTYPE_QUALITY,DEFAULT_PITCH,i==SYMBOL?L"Segoe MDL2 Assets":L"Segoe UI");
    }
    RECT r{}; GetClientRect(GetDlgItem(h,LIST),&r);
    send(LIST,LB_SETITEMHEIGHT,0,r.bottom/5);
    SendMessageW(h,WM_SETICON,ICON_SMALL,(LPARAM)LoadImageW(g_inst,MAKEINTRESOURCEW(1),IMAGE_ICON,
        px(20),px(20),LR_SHARED));
}
void box(HDC dc,RECT r,COLORREF fill,COLORREF line,int radius=8) {
    SetDCBrushColor(dc,fill); SetDCPenColor(dc,line);
    RoundRect(dc,r.left,r.top,r.right,r.bottom,px(radius*2),px(radius*2));
}
void label(HDC dc,const Key& value,RECT r,Face f,COLORREF color,UINT align=DT_LEFT) {
    SelectObject(dc,fonts[f]);
    SetTextColor(dc,color);
    DrawTextW(dc,value.c_str(),-1,&r,DT_NOPREFIX|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS|align);
}
struct View {
    Key name, via, status, level;
    DeviceKind kind=DeviceKind::Other;
    int pct=-1;
    bool active=false, saved=false;
    COLORREF accent=muted;
};
View view(const Key& key) {
    View v;
    auto saved=g_catalog.saved.find(key);
    auto entry=g_entries.find(key);
    auto found=g_catalog.available.find(key);
    const DeviceStatus* s=nullptr;
    if (saved!=g_catalog.saved.end()) {
        v.saved=true; v.name=saved->second.title(); v.via=saved->second.via;
        v.kind=saved->second.kind; v.pct=saved->second.last;
        if (entry!=g_entries.end()) s=&entry->second.st;
    } else if (found!=g_catalog.available.end()) {
        s=&found->second;
        v.name=s->name;
    } else {
        v.name=T(creating?L"New device":L"No devices yet");
        v.status=T(creating?L"Not linked":L"Scan now");
        return v;
    }
    if (s) {
        v.via=s->via;
        v.kind=s->kind;
        v.active=library::live(*s);
        if (v.active) v.pct=s->percent;
    }
    if (v.active) v.accent=v.pct<=15?red:v.pct<=30?amber:green;
    if (v.pct>=0) v.level=std::to_wstring(v.pct)+L"%";
    if (v.via.starts_with(L"USB HID ")) v.via=L"USB HID";
    v.via=T(v.via);
    v.status=T(!s || !s->connected ? L"Offline" : s->asleep ? L"asleep" :
               s->charging ? L"charging" : L"Connected");
    if (v.via==T(L"Not linked")) v.status=T(L"No live battery level");
    if (!v.active && v.pct>=0) v.status+=L" · "+Key(T(L"Last known"));
    return v;
}
wchar_t glyph(DeviceKind k) {
    switch(k){
        case DeviceKind::Mouse:return 0xE962;
        case DeviceKind::Keyboard:return 0xE765;
        case DeviceKind::Headset:return 0xE7F6;
        case DeviceKind::Gamepad:return 0xE7FC;
        case DeviceKind::Phone:return 0xE8EA;
        default:return 0xE702;
    }
}
// Rasterize only the circular meter, at 3x, in a short-lived compatible bitmap.
void meter(HDC dc,int x,int y,int diameter,const View& v) {
    int n=diameter*3;
    HDC mem=CreateCompatibleDC(dc);
    HBITMAP image=CreateCompatibleBitmap(dc,n,n);
    auto prev=SelectObject(mem,image);
    RECT rect{0,0,n,n}; FillRect(mem,&rect,panel);
    const int pad=px(10);
    SelectObject(mem,GetStockObject(NULL_BRUSH));
    for(int i=0;i<2;++i) {
        int pct=i?v.pct:100;
        if(pct<=0) continue;
        auto pen=CreatePen(PS_SOLID,px(16),i?v.accent:RGB(228,234,235));
        auto old=SelectObject(mem,pen);
        if(pct==100) Ellipse(mem,pad,pad,n-pad,n-pad);
        else {
            SetArcDirection(mem,AD_CLOCKWISE);
            double a=pct*0.06283185307179586;
            Arc(mem,pad,pad,n-pad,n-pad,n/2,0,n/2+int(n*sin(a)),n/2-int(n*cos(a)));
        }
        SelectObject(mem,old); DeleteObject(pen);
    }
    SetStretchBltMode(dc,HALFTONE);
    SetBrushOrgEx(dc,0,0,nullptr);
    StretchBlt(dc,x,y,diameter,diameter,mem,0,0,n,n,SRCCOPY);
    SelectObject(mem,prev); DeleteObject(image); DeleteDC(mem);
    label(dc,v.level.empty()?L"—":v.level,{x,y,x+diameter,y+diameter},NUMBER,v.accent,DT_CENTER);
}
bool leftSide(UINT id) { return id==100 || id==LIST || id==NEW_CARD || id==PAIR || id==SCAN; }
void draw(const DRAWITEMSTRUCT& d) {
    HDC dc=d.hDC;
    int state=SaveDC(dc);
    const auto id=d.CtlID;
    RECT r=d.rcItem;
    int h=r.bottom-r.top,w=r.right-r.left;
    OffsetViewportOrgEx(dc,r.left,r.top,nullptr);
    r={0,0,w,h};
    SelectObject(dc,GetStockObject(DC_BRUSH));
    SelectObject(dc,GetStockObject(DC_PEN));
    SetBkMode(dc,TRANSPARENT);
    const bool sel=d.itemState&ODS_SELECTED, disabled=d.itemState&ODS_DISABLED;
    wchar_t title[128]{};
    GetWindowTextW(d.hwndItem,title,128);
    FillRect(dc,&r,leftSide(id)?paper:panel);
    if (contrast) {
        const bool on=sel && id==LIST;
        FillRect(dc,&r,GetSysColorBrush(on?COLOR_HIGHLIGHT:COLOR_WINDOW));
        Key caption=title;
        if (id==LIST && d.itemID<rows.size()) {
            auto v=view(rows[d.itemID]); caption=v.name+L" "+v.status+L" "+v.level;
        } else if (id==116) { auto v=view(selected); caption=v.name+L" "+v.status+L" "+v.level; }
        label(dc,caption,r,BODY,GetSysColor(disabled?COLOR_GRAYTEXT:on?COLOR_HIGHLIGHTTEXT:COLOR_WINDOWTEXT));
    } else if (id==100) {
        label(dc,Key(1,0xe83f),{0,0,px(25),h},SYMBOL,green,DT_CENTER);
        label(dc,Key(title)+L"  "+std::to_wstring(rows.size()),{px(32),0,w,h},TITLE,ink);
    } else if (id==LIST && d.itemID<rows.size()) {
        View v=view(rows[d.itemID]);
        box(dc,{0,px(2),w, h-px(2)},sel?mint:sheet,sel?RGB(13,158,120):edge);
        label(dc,Key(1,glyph(v.kind)),{0,0,px(46),h},SYMBOL,sel?green:muted,DT_CENTER);
        label(dc,v.name,{px(46),px(4),w-px(12),h/2+px(4)},STRONG,ink);
        label(dc,(v.saved?v.via:Key(T(L"Available")))+L" · "+v.status,
              {px(46),h/2-px(3),w-px(60),h-px(5)},SMALL,muted);
        label(dc,v.level,{w-px(60),h/2-px(3),w-px(12),h-px(5)},STRONG,v.accent,DT_RIGHT);
    } else if(id==116) {
        View v=view(selected);
        int size=std::min(h-px(6),px(94)), x=size+px(16);
        meter(dc,0,(h-size)/2,size,v);
        label(dc,v.name,{x,h/2-px(40),w,h/2-px(9)},TITLE,ink);
        label(dc,v.via,{x,h/2-px(8),w,h/2+px(14)},BODY,muted);
        label(dc,v.status,{x,h/2+px(15),w,h/2+px(40)},BODY,v.accent);
    } else if (id!=LIST) {
        bool primary=id==SAVE;
        COLORREF fill=disabled?RGB(240,242,242):primary?(sel?RGB(4,94,70):green):sel?mint:sheet;
        box(dc,r,fill,primary&&!disabled?fill:edge,6);
        label(dc,title,r,(id==LINK || id==UNLINK)?SMALL:BODY,disabled?RGB(132,143,147):primary?sheet:id==REMOVE?red:ink,DT_CENTER);
    }
    if ((d.itemState&ODS_FOCUS) && !(d.itemState&ODS_NOFOCUSRECT)) {
        InflateRect(&r,-px(4),-px(5)); DrawFocusRect(dc,&r);
    }
    RestoreDC(dc,state);
}
INT_PTR handle(HWND h,UINT msg,WPARAM wp,LPARAM lp) {
    if (msg==WM_MEASUREITEM && wp==LIST) {
        reinterpret_cast<MEASUREITEMSTRUCT*>(lp)->itemHeight=px(64); return TRUE;
    }
    if (!paper) return FALSE;
    if(msg==WM_DRAWITEM && wp!=0) { draw(*reinterpret_cast<DRAWITEMSTRUCT*>(lp)); return TRUE; }
    if (msg==WM_DPICHANGED || msg==WM_SYSCOLORCHANGE) {
        release(); init(h); InvalidateRect(h,nullptr,TRUE);
    }
    if (contrast) return FALSE;
    HDC dc=(HDC)wp;
    if (msg==WM_ERASEBKGND) {
        RECT r{}; GetClientRect(h,&r);
        FillRect(dc,&r,panel);
        r.right=MulDiv(r.right,212,450);
        FillRect(dc,&r,paper);
        return TRUE;
    }
    if (msg==WM_CTLCOLORSTATIC || msg==WM_CTLCOLORLISTBOX || msg==WM_CTLCOLORBTN) {
        int id=GetDlgCtrlID((HWND)lp);
        SetTextColor(dc,(id==DETAIL||id==HELP)?muted:ink);
        SetBkColor(dc,id==LIST?page:sheet);
        return (INT_PTR)(id==LIST?paper:panel);
    }
    return FALSE;
}
}
