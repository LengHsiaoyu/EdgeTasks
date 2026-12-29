// Included by test_win_ui.cpp; all windows stay on an unswitched test desktop.
static RECT dragRect(HWND h, HWND host) {
    RECT r{};
    GetWindowRect(h,&r);
    MapWindowPoints(nullptr,host,reinterpret_cast<POINT*>(&r),2);
    return r;
}

static void dragMouse(HWND h, HWND host, UINT message, LONG x, LONG y, WPARAM keys) {
    POINT p{x,y};
    MapWindowPoints(host,h,&p,1);
    SendMessageW(h,message,keys,MAKELPARAM(p.x,p.y));
}

static void checkDialogChrome() {
    BITMAPINFO info{};
    auto& header=info.bmiHeader;
    header.biSize=sizeof(header); header.biWidth=250; header.biHeight=-230;
    header.biPlanes=1; header.biBitCount=32; header.biCompression=BI_RGB;
    void* bits=nullptr;
    const auto dc=CreateCompatibleDC(nullptr);
    const auto bitmap=dc ? CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,nullptr,0) : nullptr;
    CHECK(bitmap && bits);
    if (bitmap && bits) {
        const auto old=SelectObject(dc,bitmap);
        for (const bool dark : {false,true}) for (const int dpi : {96,144}) {
            DialogSkin skin(dpi,dark,L"",L"");
            const auto& colors=uiColors(dark);
            skin.paint(dc,{0,0,250,230});
            CHECK_EQ(GetPixel(dc,125,skin.px(1)),colors.soft);
            CHECK_EQ(GetPixel(dc,skin.px(1),115),colors.bg);
            CHECK(GetPixel(dc,0,115)!=colors.bg);
            CHECK(GetPixel(dc,0,115)!=colors.accentText);
            CHECK_EQ(GetPixel(dc,125,skin.px(30)),colors.soft);
            CHECK_EQ(GetPixel(dc,125,skin.px(45)),colors.bg);
            CHECK_EQ(GetPixel(dc,125,115),colors.bg);
        }
        SelectObject(dc,old);
    }
    if (bitmap) DeleteObject(bitmap);
    if (dc) DeleteDC(dc);
}

static void test_embedded_drag() {
    checkDialogChrome();
    auto thread=CreateThread(nullptr,0,[](void*) -> DWORD {
        auto previous=GetThreadDesktop(GetCurrentThreadId());
        auto name=L"EdgeTasks-drag-tests-"+std::to_wstring(GetCurrentProcessId());
        auto desktop=CreateDesktopW(name.c_str(),nullptr,nullptr,0,GENERIC_ALL,nullptr);
        CHECK(desktop!=nullptr);
        if (!desktop) return 1;
        if (!SetThreadDesktop(desktop)) { CHECK(false); CloseDesktop(desktop); return 1; }

        auto inst=GetModuleHandleW(nullptr);
        // Never activate this host: WSL interop can block in top-level
        // DestroyWindow on a private desktop with an enabled host.
        auto host=CreateWindowExW(WS_EX_NOACTIVATE,L"STATIC",L"drag host",WS_POPUP|WS_DISABLED,
                                  71,83,420,360,nullptr,nullptr,inst,nullptr);
        CHECK(host!=nullptr);
        if (host) {
            auto h=createSkinnedPopup(host,inst,L"STATIC",L"drag popup",250,230);
            CHECK(h!=nullptr);
            if (h) {
                DialogSkin skin(144,false,L"拖动",L"副标题");
                skin.attach(h);
                auto edit=skin.edit(10,12,85,120,24);
                bool batched=false;
                SetWindowSubclass(edit,[](HWND c,UINT m,WPARAM w,LPARAM l,UINT_PTR id,DWORD_PTR data)->LRESULT {
                    if (m==WM_WINDOWPOSCHANGED && !(reinterpret_cast<WINDOWPOS*>(l)->flags&SWP_NOSIZE))
                        *reinterpret_cast<bool*>(data)=(reinterpret_cast<WINDOWPOS*>(l)->flags&SWP_NOREDRAW)!=0;
                    return DefSubclassProc(c,m,w,l);
                },23,reinterpret_cast<DWORD_PTR>(&batched));
                constexpr UINT drive=WM_APP+61;
                CHECK(PostMessageW(h,drive,0,0));
                runEmbeddedModal(h,edit,[&](const MSG& msg) {
                    if (msg.hwnd!=h || msg.message!=drive) return false;
                    auto original=dragRect(h,host);
                    const auto originalEdit=dragRect(edit,h);
                    SetWindowTextW(edit,L"内容不丢失");
                    const POINT cornerStart{original.right-7,original.bottom-7};
                    dragMouse(h,host,WM_LBUTTONDOWN,cornerStart.x,cornerStart.y,MK_LBUTTON);
                    CHECK(GetCapture()==h);
                    dragMouse(h,host,WM_MOUSEMOVE,cornerStart.x+40,cornerStart.y+35,MK_LBUTTON);
                    auto enlarged=dragRect(h,host);
                    CHECK_EQ(enlarged.right,original.right+40);
                    CHECK_EQ(enlarged.bottom,original.bottom+35);
                    const auto resizedEdit=dragRect(edit,h);
                    CHECK(resizedEdit.right-resizedEdit.left>originalEdit.right-originalEdit.left);
                    CHECK(batched);
                    wchar_t value[20]{}; GetWindowTextW(edit,value,20);
                    CHECK_EQ(std::wstring_view(value),L"内容不丢失");
                    dragMouse(h,host,WM_MOUSEMOVE,cornerStart.x,cornerStart.y,MK_LBUTTON);
                    dragMouse(h,host,WM_LBUTTONUP,cornerStart.x,cornerStart.y,0);
                    CHECK(GetCapture()!=h);
                    auto before=dragRect(h,host);
                    CHECK(EqualRect(&before,&original));
                    SetWindowTextW(edit,L"");
                    POINT start{before.left+35,before.top+skin.px(36)};
                    dragMouse(h,host,WM_LBUTTONDOWN,start.x,start.y,MK_LBUTTON);
                    CHECK(GetCapture()==h);
                    dragMouse(h,host,WM_MOUSEMOVE,start.x+21,start.y+17,MK_LBUTTON);
                    dragMouse(h,host,WM_MOUSEMOVE,start.x+28,start.y+19,MK_LBUTTON);
                    auto after=dragRect(h,host);
                    CHECK_EQ(after.left,before.left+28);
                    CHECK_EQ(after.top,before.top+19);
                    CHECK_EQ(after.right-after.left,before.right-before.left);
                    CHECK_EQ(after.bottom-after.top,before.bottom-before.top);
                    CHECK(!GetFocus());
                    dragMouse(h,host,WM_LBUTTONUP,start.x+28,start.y+19,0);
                    CHECK(GetCapture()!=h);
                    dragMouse(h,host,WM_MOUSEMOVE,start.x+50,start.y+50,MK_LBUTTON);
                    auto released=dragRect(h,host);
                    CHECK(EqualRect(&released,&after));

                    // Neither the subtitle nor an edit may start a title drag.
                    dragMouse(h,host,WM_LBUTTONDOWN,after.left+35,after.top+skin.px(48),MK_LBUTTON);
                    CHECK(GetCapture()!=h);
                    dragMouse(h,host,WM_MOUSEMOVE,999,900,MK_LBUTTON);
                    auto subtitle=dragRect(h,host);
                    CHECK(EqualRect(&subtitle,&after));
                    SendMessageW(edit,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(8,8));
                    SendMessageW(edit,WM_LBUTTONUP,0,MAKELPARAM(8,8));
                    CHECK(!GetFocus() && GetCapture()!=h);

                    dragMouse(h,host,WM_LBUTTONDOWN,after.left+35,after.top+31,MK_LBUTTON);
                    const POINT corner{420-(after.right-after.left)+35,360-(after.bottom-after.top)+31};
                    dragMouse(h,host,WM_MOUSEMOVE,corner.x,corner.y,MK_LBUTTON);
                    auto bottomRight=dragRect(h,host);
                    CHECK_EQ(bottomRight.right,420);
                    CHECK_EQ(bottomRight.bottom,360);
                    dragMouse(h,host,WM_MOUSEMOVE,35,31,MK_LBUTTON);
                    auto topLeft=dragRect(h,host);
                    CHECK_EQ(topLeft.left,0);
                    CHECK_EQ(topLeft.top,0);
                    dragMouse(h,host,WM_MOUSEMOVE,corner.x,corner.y,MK_LBUTTON);

                    auto nested=createSkinnedPopup(h,inst,L"STATIC",L"nested drag",180,140);
                    CHECK(nested && GetAncestor(nested,GA_PARENT)==host);
                    if (nested) {
                        DialogSkin inner(96,false,L"确认",L"");
                        inner.attach(nested);
                        auto innerEdit=inner.edit(10,12,85,120,24);
                        CHECK(PostMessageW(nested,drive,0,0));
                        runEmbeddedModal(nested,innerEdit,[&](const MSG& innerMsg) {
                            if (innerMsg.hwnd!=nested || innerMsg.message!=drive) return false;
                            CHECK(activeEmbeddedModal(host)==nested && !IsWindowEnabled(h));
                            CHECK(!GetFocus() && GetCapture()!=h);
                            dragMouse(h,host,WM_LBUTTONDOWN,bottomRight.left+35,bottomRight.top+31,MK_LBUTTON);
                            dragMouse(h,host,WM_MOUSEMOVE,-999,-900,MK_LBUTTON);
                            auto inactive=dragRect(h,host);
                            CHECK(GetCapture()!=h && EqualRect(&inactive,&bottomRight));

                            auto centered=dragRect(nested,host);
                            dragMouse(nested,host,WM_LBUTTONDOWN,centered.left+35,centered.top+25,MK_LBUTTON);
                            CHECK(GetCapture()==nested);
                            dragMouse(nested,host,WM_MOUSEMOVE,420-(centered.right-centered.left)+35,
                                      360-(centered.bottom-centered.top)+25,MK_LBUTTON);
                            auto innerEdge=dragRect(nested,host);
                            CHECK_EQ(innerEdge.right,420);
                            CHECK_EQ(innerEdge.bottom,360);

                            // A resize clamps both siblings, not just the current modal.
                            constexpr UINT resizeFlags=SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE;
                            SetWindowPos(host,nullptr,0,0,310,265,resizeFlags);
                            auto shrunk=dragRect(h,host), innerShrunk=dragRect(nested,host);
                            CHECK_EQ(shrunk.right,310);
                            CHECK_EQ(shrunk.bottom,265);
                            CHECK_EQ(innerShrunk.right,310);
                            CHECK_EQ(innerShrunk.bottom,265);
                            SetWindowPos(host,nullptr,0,0,155,125,resizeFlags);
                            auto tight=dragRect(h,host), innerTight=dragRect(nested,host);
                            CHECK(EqualRect(&tight,&innerTight));
                            CHECK(tight.left==0 && tight.top==0 && tight.right==155 && tight.bottom==125);
                            SetWindowPos(host,nullptr,0,0,420,360,resizeFlags);
                            auto grown=dragRect(h,host), innerGrown=dragRect(nested,host);
                            CHECK(grown.left==0 && grown.top==0 && grown.right==250 && grown.bottom==230);
                            CHECK(innerGrown.left==0 && innerGrown.top==0 && innerGrown.right==180 && innerGrown.bottom==140);
                            if (!PostMessageW(innerEdit,WM_KEYDOWN,VK_ESCAPE,0)) { CHECK(false); DestroyWindow(nested); }
                            return true;
                        });
                        CHECK(activeEmbeddedModal(host)==h && IsWindowEnabled(h));
                        CHECK(!GetFocus() && GetCapture()!=nested && GetCapture()!=h);
                        auto restored=dragRect(h,host);
                        dragMouse(h,host,WM_LBUTTONDOWN,restored.left+35,restored.top+31,MK_LBUTTON);
                        CHECK(GetCapture()==h);
                        SetCapture(edit);
                        dragMouse(h,host,WM_MOUSEMOVE,999,900,MK_LBUTTON);
                        auto lostCapture=dragRect(h,host);
                        CHECK(GetCapture()==edit && EqualRect(&restored,&lostCapture));
                        ReleaseCapture();
                        auto start=dragRect(h,host);
                        SetWindowTextW(edit,L"保留输入");
                        SendMessageW(edit,EM_SETSEL,1,3);
                        dragMouse(h,host,WM_LBUTTONDOWN,start.left+35,start.top+31,MK_LBUTTON);
                        // The dialog, not the pointer, crosses the panel edge. Its frame
                        // must follow pixel-for-pixel on both sides of the transition.
                        const LONG flushRight=420-(start.right-start.left)+35;
                        for (const LONG delta : {-1L,0L,1L,2L,1L,0L,-1L}) {
                            dragMouse(h,host,WM_MOUSEMOVE,flushRight+delta,132,MK_LBUTTON);
                            const auto r=dragRect(h,host);
                            CHECK_EQ(r.right,420+delta);
                            CHECK_EQ(r.top,101);
                            CHECK_EQ(r.right-r.left,start.right-start.left);
                            CHECK_EQ(r.bottom-r.top,start.bottom-start.top);
                            CHECK_EQ(GetAncestor(h,GA_PARENT)==host,delta<=0);
                            if (delta>0) CHECK(GetWindow(h,GW_OWNER)==host);
                            CHECK(GetCapture()==h && activeEmbeddedModal(h)==h);
                        }
                        dragMouse(h,host,WM_MOUSEMOVE,460,132,MK_LBUTTON);
                        auto floating=dragRect(h,host);
                        CHECK(GetAncestor(h,GA_PARENT)!=host && GetWindow(h,GW_OWNER)==host);
                        CHECK(floating.right>420 && activeEmbeddedModal(h)==h);
                        CHECK(GetDlgItem(h,10)==edit && GetCapture()==h);
                        dragMouse(h,host,WM_LBUTTONUP,460,132,0);
                        CHECK(GetCapture()!=h);
                        auto fromFloat=createSkinnedPopup(h,inst,L"STATIC",L"from floating",90,90);
                        CHECK(fromFloat && GetAncestor(fromFloat,GA_PARENT)==host);
                        if (fromFloat) {
                            CHECK(PostMessageW(fromFloat,drive,0,0));
                            runEmbeddedModal(fromFloat,nullptr,[&](const MSG& msg) {
                                if (msg.hwnd!=fromFloat || msg.message!=drive) return false;
                                CHECK(activeEmbeddedModal(h)==fromFloat && !IsWindowEnabled(h));
                                CHECK(!(GetWindowLongPtrW(h,GWL_STYLE)&WS_VISIBLE));
                                DestroyWindow(fromFloat);
                                return true;
                            });
                            CHECK(activeEmbeddedModal(host)==h && IsWindowEnabled(h));
                            CHECK(GetWindowLongPtrW(h,GWL_STYLE)&WS_VISIBLE);
                        }
                        dragMouse(h,host,WM_LBUTTONDOWN,floating.left+35,floating.top+31,MK_LBUTTON);
                        dragMouse(h,host,WM_MOUSEMOVE,150,130,MK_LBUTTON);
                        dragMouse(h,host,WM_LBUTTONUP,150,130,0);
                        CHECK(GetAncestor(h,GA_PARENT)==host && activeEmbeddedModal(host)==h);
                        auto docked=dragRect(h,host);
                        CHECK(docked.left>=0 && docked.top>=0 && docked.right<=420 && docked.bottom<=360);
                        wchar_t text[32]{};
                        GetWindowTextW(edit,text,32);
                        CHECK_EQ(std::wstring_view(text),L"保留输入");
                        CHECK_EQ(SendMessageW(edit,EM_GETSEL,0,0),MAKELONG(1,3));
                    }
                    // The top-right × remains an ordinary button over the title band.
                    SendMessageW(GetDlgItem(h,6550),BM_CLICK,0,0);
                    MSG close{};
                    const bool requested=PeekMessageW(&close,h,WM_CLOSE,WM_CLOSE,PM_NOREMOVE);
                    CHECK(requested);
                    if (!requested) DestroyWindow(h);
                    return true;
                });
            }
            DestroyWindow(host);
        }
        SetThreadDesktop(previous);
        CloseDesktop(desktop);
        return 0;
    },nullptr,0,nullptr);
    CHECK(thread!=nullptr);
    if (thread) {
        CHECK_EQ(WaitForSingleObject(thread,10000),WAIT_OBJECT_0);
        CloseHandle(thread);
    }
}
