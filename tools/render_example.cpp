// Render an isolated example with the application's real Win32/RichEdit UI.
// This does not launch sync or read/write the user's bin/notes.json.
#include "../main.cpp"
#include <iostream>

void selectExample(const wchar_t* text){
    auto contents=controlText(edit);auto start=contents.find(text);
    if(start==wstring::npos)throw runtime_error("missing example text");
    SendMessage(edit,EM_SETSEL,start,start+wcslen(text));
}
void exampleFont(const wchar_t* text,int points,COLORREF color,DWORD effects=0){
    selectExample(text);CHARFORMAT2 format{sizeof(format)};
    format.dwMask=CFM_SIZE|CFM_COLOR|CFM_BOLD|CFM_ITALIC|CFM_STRIKEOUT;
    format.yHeight=points*20;format.crTextColor=color;format.dwEffects=effects;
    SendMessage(edit,EM_SETCHARFORMAT,SCF_SELECTION,(LPARAM)&format);
}
int wmain(int argc,wchar_t** argv)try{
    if(argc!=2)throw runtime_error("usage: render-example <output-directory>");
    winrt::init_apartment(winrt::apartment_type::single_threaded);
    INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_BAR_CLASSES};InitCommonControlsEx(&controls);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    base=fs::absolute(argv[1]);fs::create_directories(base);file=base/L".example-input-not-used.json";
    deviceId=L"00000000-0000-0000-0000-000000000001";deviceName=L"Example desktop";
    LoadLibrary(L"Msftedit.dll");auto instance=GetModuleHandle(nullptr);
    WNDCLASS type{};type.lpfnWndProc=proc;type.hInstance=instance;type.lpszClassName=L"StickyNotesExample";
    type.hCursor=LoadCursor(nullptr,IDC_ARROW);type.hbrBackground=(HBRUSH)(COLOR_BTNFACE+1);RegisterClass(&type);
    const int width=MulDiv(560,GetDpiForSystem(),96),height=MulDiv(730,GetDpiForSystem(),96);
    HWND window=CreateWindow(type.lpszClassName,L"MyStickyNotes Example",WS_POPUP,0,0,width,height,nullptr,nullptr,instance,nullptr);
    if(!window)throw runtime_error("create example window");
    loading=true;SendMessage(edit,EM_SETEVENTMASK,0,0);
    const wchar_t* content=
        L"把今天，写得简单一点。\r"
        L"MyStickyNotes  /  工作 · 学习 · 生活\r\r"
        L"今日计划\r"
        L"整理本周的研究笔记\r"
        L"完善项目 README 和演示截图\r"
        L"17:30 出门散步，让思绪休息一下\r\r"
        L"开发小记\r"
        L"Keep it simple. Make it useful.\r"
        L"记录灵感，也记住下一步要做的事。\r\r"
        L"发布前的三步\r"
        L"检查功能与数据迁移\r"
        L"运行测试，确认同步正常\r"
        L"打包发布，写下更新说明\r\r"
        L"已完成：备份笔记，整理桌面。";
    SetWindowText(edit,content);SendMessage(edit,EM_SETSEL,0,-1);
    CHARFORMAT2 body{sizeof(body)};body.dwMask=CFM_FACE|CFM_SIZE|CFM_COLOR;
    wcscpy_s(body.szFaceName,L"Microsoft YaHei UI");body.yHeight=240;body.crTextColor=RGB(49,45,40);
    SendMessage(edit,EM_SETCHARFORMAT,SCF_ALL,(LPARAM)&body);
    PARAFORMAT2 paragraph{sizeof(paragraph)};paragraph.dwMask=PFM_LINESPACING|PFM_SPACEAFTER;
    paragraph.bLineSpacingRule=5;paragraph.dyLineSpacing=26;paragraph.dySpaceAfter=35;
    SendMessage(edit,EM_SETPARAFORMAT,0,(LPARAM)&paragraph);
    exampleFont(L"把今天，写得简单一点。",21,RGB(59,48,84),CFE_BOLD);
    exampleFont(L"MyStickyNotes  /  工作 · 学习 · 生活",10,RGB(118,105,92));
    for(auto title:{L"今日计划",L"开发小记",L"发布前的三步"})exampleFont(title,13,RGB(108,77,142),CFE_BOLD);
    exampleFont(L"Keep it simple. Make it useful.",13,RGB(72,113,103),CFE_ITALIC);
    exampleFont(L"已完成：备份笔记，整理桌面。",11,RGB(139,128,114),CFE_STRIKEOUT);
    auto contents=controlText(edit);
    auto list=[&](const wchar_t* first,const wchar_t* last,WORD numbering){
        auto start=contents.find(first),end=contents.find(last)+wcslen(last);SendMessage(edit,EM_SETSEL,start,end);
        PARAFORMAT2 format{sizeof(format)};format.dwMask=PFM_NUMBERING|PFM_NUMBERINGSTART|PFM_NUMBERINGSTYLE|PFM_OFFSET;
        format.wNumbering=numbering;format.wNumberingStart=1;format.wNumberingStyle=PFNS_PERIOD;format.dxOffset=280;
        SendMessage(edit,EM_SETPARAFORMAT,0,(LPARAM)&format);
    };
    list(L"整理本周的研究笔记",L"17:30 出门散步，让思绪休息一下",PFN_BULLET);
    list(L"检查功能与数据迁移",L"打包发布，写下更新说明",PFN_ARABIC);
    languageFaces[0]=L"Segoe UI";languageFaces[1]=L"Microsoft YaHei UI";
    deriveScrollColors();file=base/L"example-notes.json";dirty=true;
    if(!save())throw runtime_error("save example notes");
    // The hidden window uses exactly the same control layout and painting code.
    layout(window);theme();SendMessage(edit,EM_SETSEL,0,0);SendMessage(edit,EM_HIDESELECTION,TRUE,0);
    if(!(GetWindowLongPtr(edit,GWL_STYLE)&WS_VSCROLL))ShowWindow(bar,SW_HIDE);
    HDC screen=GetDC(window),memory=CreateCompatibleDC(screen);HBITMAP bitmap=CreateCompatibleBitmap(screen,width,height);
    HGDIOBJ previous=SelectObject(memory,bitmap);
    SendMessage(window,WM_PRINT,(WPARAM)memory,PRF_CLIENT|PRF_CHILDREN|PRF_ERASEBKGND);
    CLSID png;CLSIDFromString(L"{557cf406-1a04-11d3-9a73-0000f81ef32e}",&png);
    {Gdiplus::Bitmap image(bitmap,nullptr);if(image.Save((base/L"sticky-notes-example.png").c_str(),&png,nullptr)!=Gdiplus::Ok)throw runtime_error("save screenshot");}
    SelectObject(memory,previous);DeleteObject(bitmap);DeleteDC(memory);ReleaseDC(window,screen);DestroyWindow(window);
    std::cout<<"Saved example-notes.json and sticky-notes-example.png\n";return 0;
}catch(const exception& error){std::cerr<<error.what()<<"\n";return 1;}
