#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <windowsx.h>
#include <objidl.h>
#include <gdiplus.h>
#include <fstream>
#include <iterator>
#include <array>
#include "view.hpp"

constexpr int W=1280,H=452;
static View app;
static Scene& a=app.scene;
alignas(16) static uint16_t frame[W*H],bg[W*H];
static lv_display_t* display;
static int controlClick=0;
static unsigned long long lastTime;
static int demoStart=-1;
// 原画中桌沿高度略有不同。把干净木纹平铺到新桌沿，保留左边道具的原始轮廓。
static void layoutTable(int role){
    static constexpr int edge[]={339,337,334,336,333};
    const int old=edge[role];
    uint16_t wood[64][180];
    for(int y=0;y<64;y++)std::copy_n(bg+(old+y)*W+360,180,wood[y]);
    for(int y=Layout::top;y<old+6;y++){
        auto row=bg+y*W;
        // 按行找物件两侧的墨线。杯口和纸箱的浅色部分不应被木纹覆盖。
        auto outline=[&](int left,int right){
            int lo=W,hi=-1;
            for(int x=left;x<=right;x++){
                unsigned p=row[x],r=p>>11,g=(p>>5)&63,b=p&31;
                if(role==4?(r<6 && g<9):(r<14 && g<28 && b<17)){
                    lo=std::min(lo,x);hi=x;
                }
            }
            return std::pair<int,int>{lo,hi};
        };
        auto cup=outline(35,role==3?std::min(184,143+2*(y-308)):179);
        auto leaf=outline(216,278);
        for(int x=0;x<W;x++){
            if(x>=cup.first && x<=cup.second)continue;
            if(role==1 && x>=leaf.first && x<=leaf.second)continue;
            if((role==1||role==4) && x>72 && x<159 && y<320 && (row[x]&31)>=26 && ((row[x]>>5)&63)>43)continue;
            if(role==3 && x>=180 && x<218 && y<330 && (row[x]>>11)<14)continue;
            int phase=x%360;
            row[x]=wood[y-Layout::top][phase<180?phase:359-phase];
        }
    }
}
static void loadBackground(Gdiplus::Bitmap& img,int role=0){
    Gdiplus::Bitmap tmp(W,H,PixelFormat32bppRGB);
    Gdiplus::Graphics g(&tmp);
    g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
    Gdiplus::ImageAttributes attr;
    attr.SetWrapMode(Gdiplus::WrapModeTileFlipXY);
    g.DrawImage(&img,Gdiplus::Rect(0,0,W,H),0,0,img.GetWidth(),img.GetHeight(),Gdiplus::UnitPixel,&attr);
    Gdiplus::BitmapData bits;
    Gdiplus::Rect r(0,0,W,H);
    tmp.LockBits(&r,Gdiplus::ImageLockModeRead,PixelFormat32bppRGB,&bits);
    for(int y=0;y<H;y++)for(int x=0;x<W;x++){
        auto p=(unsigned char*)bits.Scan0+y*bits.Stride+4*x;
        bg[y*W+x]=((p[2]&248)<<8)|((p[1]&252)<<3)|(p[0]>>3);
    }
    tmp.UnlockBits(&bits);
    layoutTable(role);
}
static void init(){
    ULONG_PTR token;
    Gdiplus::GdiplusStartupInput init;
    Gdiplus::GdiplusStartup(&token,&init,nullptr);
    auto res=FindResource(nullptr,MAKEINTRESOURCE(1),RT_RCDATA);
    auto data=LockResource(LoadResource(nullptr,res));
    auto len=SizeofResource(nullptr,res);
    IStream* stream=nullptr;
    CreateStreamOnHGlobal(nullptr,TRUE,&stream);
    stream->Write(data,len,nullptr);
    stream->Seek({},STREAM_SEEK_SET,nullptr);
    {
        Gdiplus::Bitmap img(stream);
        loadBackground(img);
    }
    stream->Release();Gdiplus::GdiplusShutdown(token);
    char dir[MAX_PATH];GetWindowsDirectoryA(dir,MAX_PATH);
    for(auto name:{"ariblk.ttf","arialbd.ttf","segoeuib.ttf"}){
        std::ifstream f(std::string(dir)+"\\Fonts\\"+name,std::ios::binary);
        if(f){app.ttf.assign(std::istreambuf_iterator<char>(f),{});break;}
    }
    lv_init();
    app.desk.header.magic=LV_IMAGE_HEADER_MAGIC;app.desk.header.cf=LV_COLOR_FORMAT_RGB565;
    app.desk.header.w=W;app.desk.header.h=H;app.desk.header.stride=W*2;
    app.desk.data=(uint8_t*)bg;app.desk.data_size=sizeof(bg);
    display=lv_display_create(W,H);
    lv_display_set_color_format(display,LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(display,frame,nullptr,sizeof(frame),LV_DISPLAY_RENDER_MODE_FULL);
    lv_display_set_flush_cb(display,[](lv_display_t* d,const lv_area_t*,uint8_t*){lv_display_flush_ready(d);});
    auto screen=lv_screen_active();
    lv_obj_remove_style_all(screen);
    lv_obj_add_event_cb(screen,[](lv_event_t* e){app.draw(lv_event_get_layer(e));},LV_EVENT_DRAW_MAIN,nullptr);
    a.board.build();
    app.initLegends();
}
static void render(int dt){
    a.step(dt);
    lv_tick_inc(dt);
    lv_obj_invalidate(lv_screen_active());
    lv_refr_now(display);
}
static void sequence(int t, int prev){
    auto past=[&](int ms){return prev<ms&&ms<=t;};
    if(past(0))a.selectTheme(0);
    if(past(6800))a.selectTheme(1);
    auto tap=[&](int when,int sc,int hold=105){
        if(past(when))a.key(sc,true);
        if(past(when+hold))a.key(sc,false);
    };
    tap(500,30);tap(810,37);tap(1110,331,340);tap(1160,37,290);
    tap(1680,28);tap(2040,57);tap(2240,28);
    int typing[]={16,23,32,38,33,36,17,35,30,37,31,38,20,21,18,24};
    for(int i=0;i<16;++i)tap(2580+95*i,typing[i],77);
    auto drag=[&](int from,int to){
        if(t>=from&&t<=to){
            double z=(t-from)/double(to-from);
            a.move(.5+.48*sin(6.28*z),.5+.46*cos(6.28*z));
        }
    };
    auto click=[&](int when,int b,int hold=170){
        if(past(when))a.button(b,true);
        if(past(when+hold))a.button(b,false);
    };
    drag(4210,6400);click(4510,0,730);click(5400,1);click(6040,2);
    tap(7160,29,610);tap(7300,42,440);tap(7440,46,250);
    tap(8090,331);tap(8430,333);tap(8740,328);tap(8990,336);
    tap(9360,1);tap(9680,88);tap(10010,28);
    drag(10400,12900);click(10700,0,1080);tap(10900,33);tap(11080,32);tap(11340,30);
    click(12000,1);click(12500,2);
    if(past(11300))a.selectTheme(2);
    tap(13700,8,230);tap(14030,333,220);tap(14400,57);tap(14660,28);
    tap(15020,331,360);tap(15060,37,310);
}
static int scan(WPARAM vk,LPARAM lp){
    if(vk==VK_PAUSE)return 325;
    if(vk==VK_SNAPSHOT)return 311;
    if(vk==VK_NUMLOCK)return 69;
    return int((lp>>16)&0x1ff);
}
static void manual(){if(demoStart>=0){demoStart=-1;a.clear();}}
static LRESULT CALLBACK proc(HWND win,UINT msg,WPARAM wp,LPARAM lp){
    switch(msg){
    case WM_CLOSE:DestroyWindow(win);return 0;
    case WM_DESTROY:PostQuitMessage(0);return 0;
    case WM_KILLFOCUS: manual();a.clear();controlClick=0;return 0;
    case WM_CAPTURECHANGED:controlClick=0;for(int i=0;i<3;++i)if(a.buttons[i])a.button(i,false);return 0;
    case WM_KEYDOWN:case WM_SYSKEYDOWN:case WM_KEYUP:case WM_SYSKEYUP:{
        if(msg==WM_SYSKEYDOWN&&wp==VK_F4)return DefWindowProcW(win,msg,wp,lp);
        manual();
        int code=scan(wp,lp);
        bool down=msg==WM_KEYDOWN||msg==WM_SYSKEYDOWN;
        a.key(code,down);
        if(!down&&wp==VK_SNAPSHOT&&a.ms-a.board.find(code)->hit>180){a.key(code,true);a.key(code,false);}
        return 0;
    }
    case WM_MOUSEMOVE:case WM_LBUTTONDOWN:case WM_RBUTTONDOWN:case WM_MBUTTONDOWN:
    case WM_LBUTTONUP:case WM_RBUTTONUP:case WM_MBUTTONUP:{
        RECT r;GetClientRect(win,&r);
        if(!r.right||!r.bottom)return 0;
        int x=MulDiv(GET_X_LPARAM(lp),W,r.right),y=MulDiv(GET_Y_LPARAM(lp),H,r.bottom);
        if(msg==WM_LBUTTONDOWN&&x>=60&&x<=362&&y>=227&&y<=273){
            manual();a.selectTheme(View::themeAt(x));controlClick=1;SetCapture(win);return 0;
        }
        if(msg==WM_LBUTTONDOWN&&x>=38&&x<=184&&y>=321&&y<=433){
            if(demoStart<0){a.clear();demoStart=a.ms;}else manual();
            controlClick=1;SetCapture(win);return 0;
        }
        if(controlClick){if(msg==WM_LBUTTONUP){controlClick=0;ReleaseCapture();}return 0;}
        if(msg!=WM_MOUSEMOVE)manual();
        if(demoStart>=0)return 0;
        a.move(x/double(W),y/double(H));
        if(msg!=WM_MOUSEMOVE){
            int b=msg==WM_LBUTTONDOWN||msg==WM_LBUTTONUP?0:msg==WM_RBUTTONDOWN||msg==WM_RBUTTONUP?1:2;
            bool down=msg==WM_LBUTTONDOWN||msg==WM_RBUTTONDOWN||msg==WM_MBUTTONDOWN;
            a.button(b,down);
            if(down)SetCapture(win);
            else if(!a.buttons[0]&&!a.buttons[1]&&!a.buttons[2])ReleaseCapture();
        }
        return 0;
    }
    case WM_TIMER:{
        auto now=GetTickCount64();
        int dt=std::clamp(int(now-lastTime),1,80);lastTime=now;
        if(demoStart>=0){
            int t=a.ms-demoStart;
            if(!t)sequence(0,-1);
            sequence(t+dt,t);
            if(t+dt>=16000)manual();
        }
        a.ms+=dt;render(dt);InvalidateRect(win,nullptr,FALSE);return 0;
    }
    case WM_PAINT:{
        PAINTSTRUCT p;HDC dc=BeginPaint(win,&p);RECT r;GetClientRect(win,&r);
        struct {BITMAPINFOHEADER hdr;DWORD masks[3];} bi={};
        bi.hdr.biSize=sizeof(BITMAPINFOHEADER);bi.hdr.biWidth=W;bi.hdr.biHeight=-H;
        bi.hdr.biPlanes=1;bi.hdr.biBitCount=16;bi.hdr.biCompression=BI_BITFIELDS;
        bi.masks[0]=0xf800;bi.masks[1]=0x7e0;bi.masks[2]=0x1f;
        SetStretchBltMode(dc,HALFTONE);SetBrushOrgEx(dc,0,0,nullptr);
        StretchDIBits(dc,0,0,r.right,r.bottom,0,0,W,H,frame,(BITMAPINFO*)&bi,DIB_RGB_COLORS,SRCCOPY);
        EndPaint(win,&p);return 0;
    }
    }
    return DefWindowProcW(win,msg,wp,lp);
}
// 用本窗口的消息入口回放，不发送系统级输入，也不需要真实设备。
static int check(HWND win){
    RECT r;GetClientRect(win,&r);
    auto at=[&](int x,int y){return MAKELPARAM(MulDiv(x,r.right,W),MulDiv(y,r.bottom,H));};
    auto msg=[&](UINT id,WPARAM w,LPARAM p){return SendMessageW(win,id,w,p);};
    for(unsigned theme=0;theme<View::themeCount;theme++){
        int x=View::themeX(theme);
        msg(WM_LBUTTONDOWN,0,at(x,250));msg(WM_LBUTTONUP,0,at(x,250));
        if(a.theme!=theme||a.board.keys.size()!=87)return 10;
        for(auto& k:a.board.keys){
            int prior=a.count;
            LPARAM code=LPARAM(k.scan)<<16;
            msg(WM_KEYDOWN,0,code);msg(WM_KEYDOWN,0,code);
            if(!k.down||prior+1!=a.count)return 11;
            a.ms+=66;render(66);
            auto left=a.strike(0),right=a.strike(1);
            if(!k.down||a.bubbles.empty()||a.bubbles.back().label!=k.label)return 12;
            if(k.w ? (left!=&k && right!=&k) : (left || right))return 23;
            msg(WM_KEYUP,0,code);
            if(k.down)return 13;
            a.ms+=200;render(200);
        }
        {
            int prev=a.count;
            msg(WM_KEYDOWN,0,71<<16);
            if(a.count!=prev)return 14;
        }
        for(int b=0;b<3;b++){
            UINT down[]={WM_LBUTTONDOWN,WM_RBUTTONDOWN,WM_MBUTTONDOWN};
            UINT up[]={WM_LBUTTONUP,WM_RBUTTONUP,WM_MBUTTONUP};
            // 新鼠标活动区宽 74 px，回放横跨屏幕的拖动并检查两端净距。
            msg(down[b],0,at(60,140));a.ms+=100;render(100);
            double before=a.mouse.x;
            msg(WM_MOUSEMOVE,0,at(1230,392));a.ms+=100;render(100);
            if(!a.buttons[b]||a.mouse.x-before<55||before<364||a.mouse.x+49>=Layout::leftEdge)return 15;
            msg(up[b],0,at(1230,392));
            if(a.buttons[b])return 16;
        }
        msg(WM_KEYDOWN,0,28<<16);msg(WM_LBUTTONDOWN,0,at(520,350));
        msg(WM_KILLFOCUS,0,0);
        if(a.board.find(28)->down||a.buttons[0]||!a.bubbles.empty())return 17;
        ReleaseCapture();
    }
    if(a.clicks!=4*View::themeCount||a.count!=88*View::themeCount)return 18;
    a.selectTheme(0);
    msg(WM_KEYDOWN,0,331<<16);msg(WM_KEYDOWN,0,37<<16);
    a.ms+=125;render(125);
    if(!a.strike(0)||!a.strike(1)||a.strike(0)->scan!=331||a.strike(1)->scan!=37)return 21;
    msg(WM_LBUTTONDOWN,0,at(290,240));msg(WM_LBUTTONUP,0,at(290,240));
    if(a.theme!=View::themeAt(290)||!a.strike(0)||!a.strike(1))return 22;
    a.clear();
    msg(WM_LBUTTONDOWN,0,at(100,376));msg(WM_LBUTTONUP,0,at(100,376));
    if(demoStart<0)return 19;
    msg(WM_KEYDOWN,0,30<<16);
    if(demoStart>=0||!a.board.find(30)->down)return 20;
    return 0;
}
static int replay(){
    app.replay=true;
    for(unsigned theme=0;theme<View::themeCount;theme++){
        a.selectTheme(theme);
        for(auto& k:a.board.keys){
            a.key(k.scan,true); assert(k.down);a.key(k.scan,false);assert(!k.down);
        }
    }
    a.count=1286;a.selectTheme(0);
    FILE* f=fopen("frames.rgb565","wb");
    if(!f)return 2;
    int prev=-1;
    for(int i=0;i<480;i++){
        a.ms=i*1000/30;sequence(a.ms,prev);render(a.ms-prev);
        if(fwrite(frame,1,sizeof(frame),f)!=sizeof(frame))return 3;
        prev=a.ms;
    }
    fclose(f);
    return 0;
}
int WINAPI WinMain(HINSTANCE h,HINSTANCE,LPSTR cmd,int show){
    SetProcessDPIAware();init();
    if(strstr(cmd,"--capture"))return replay();
    render(33);
    WNDCLASSW c={};c.lpfnWndProc=proc;c.hInstance=h;c.hCursor=LoadCursor(nullptr,IDC_ARROW);
    c.hIcon=LoadIconW(h,MAKEINTRESOURCEW(2));c.lpszClassName=L"CatDeskLVGL";
    RegisterClassW(&c);
    int w=std::min(W,GetSystemMetrics(SM_CXSCREEN)-50);
    RECT area={0,0,w,MulDiv(w,H,W)};
    DWORD style=WS_CAPTION|WS_SYSMENU|WS_MINIMIZEBOX;
    AdjustWindowRect(&area,style,FALSE);
    auto win=CreateWindowW(c.lpszClassName,L"黑猫工位    ·    点击咖啡杯播放演示    |    87 键    |    LVGL 9.3",style,
        CW_USEDEFAULT,CW_USEDEFAULT,area.right-area.left,area.bottom-area.top,nullptr,nullptr,h,nullptr);
    if(!win)return 4;
    a.count=0;a.clicks=0;
    if(strstr(cmd,"--check"))return check(win);
    render(33);
    ShowWindow(win,show);lastTime=GetTickCount64();SetTimer(win,1,30,nullptr);
    MSG m;
    while(GetMessageW(&m,nullptr,0,0)>0) DispatchMessageW(&m);
    return 0;
}
