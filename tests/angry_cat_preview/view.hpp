#pragma once
#include "lvgl.h"
#include "keys.hpp"
#include <map>
#include <ctime>
using Color=unsigned;
constexpr Color ink=0x2e221d, black=0x271f1c, cream=0xfff5e1, yellow=0xffde24, orange=0xff9025;
struct View {
    Scene scene;
    lv_layer_t* layer;
    lv_image_dsc_t desk={};
    std::vector<unsigned char> ttf;
    std::map<int,lv_font_t*> fonts;
    bool replay=false;
    const lv_font_t* font(int size){
        auto& f=fonts[size];
        if(!f) f=lv_tiny_ttf_create_data(ttf.data(),ttf.size(),size);
        return f?f:LV_FONT_DEFAULT;
    }
    void box(int x,int y,int w,int h,int radius,Color fill,int border=0,Color edge=ink,int opacity=255){
        lv_draw_rect_dsc_t d;
        lv_draw_rect_dsc_init(&d);
        d.radius=radius;d.bg_color=lv_color_hex(fill);d.bg_opa=opacity;
        d.border_width=border;d.border_color=lv_color_hex(edge);d.border_opa=opacity;
        lv_area_t a={x,y,x+w-1,y+h-1};
        lv_draw_rect(layer,&d,&a);
    }
    void line(double x,double y,double endX,double endY,int w,Color c){
        lv_draw_line_dsc_t d;
        lv_draw_line_dsc_init(&d);
        d.round_end=d.round_start=1;d.width=w;d.color=lv_color_hex(c);
        d.p1={(int)round(x),(int)round(y)};d.p2={(int)round(endX),(int)round(endY)};
        lv_draw_line(layer,&d);
    }
    void curve(Point a,Point b,Point c,Point end,int thick,Color color,int n=24) {
        Point p=a;
        for(int i=1;i<=n;++i){
            double t=i/double(n),u=1-t;
            auto calc=[&](double w,double x,double y,double z){return u*u*u*w+3*t*u*u*x+3*t*t*u*y+t*t*t*z;};
            Point q={calc(a.x,b.x,c.x,end.x),calc(a.y,b.y,c.y,end.y)};
            line(p.x,p.y,q.x,q.y,thick,color);p=q;
        }
    }
    void label(int x,int y,int size,const std::string& str,Color c=ink,int spacing=0,int opacity=255){
        auto f=font(size);
        lv_draw_label_dsc_t d;
        lv_draw_label_dsc_init(&d);
        d.text=str.c_str();d.text_local=1;d.color=lv_color_hex(c);d.font=f;
        d.letter_space=spacing;d.opa=opacity;
        int width=lv_text_get_width(str.c_str(),str.size(),f,spacing);
        int h=lv_font_get_line_height(f);
        lv_area_t a={x-width/2,y-h/2,x+width/2+8,y+h/2+5};
        lv_draw_label(layer,&d,&a);
    }
    void star(int x,int y,int r,Color col){
        for(int i=-r;i<=r;i++){
            int k=int(r*.76*pow(1.-abs(i)/double(r),2));
            box(x-k,y+i,2*k+1,1,0,col);
        }
    }
    void keyboardIcon(int x,int y){
        box(x,y,42,25,6,cream,3);
        for(int j=0;j<2;++j)for(int i=0;i<5;++i)
            box(x+7+6*i,y+6+5*j,4,3,1,ink);
        box(x+12,y+16,18,3,1,ink);
    }
    void clock(bool baseOnly=false){
        char date[48],timebuf[16],stat[40];
        std::time_t now=std::time(nullptr);auto local=*std::localtime(&now);
        if(replay){local.tm_wday=4;local.tm_mon=11;local.tm_mday=17;local.tm_hour=16;local.tm_min=53;}
        const char* day[]={"SUN","MON","TUE","WED","THU","FRI","SAT"};
        snprintf(date,sizeof(date),"%s  %02d/%02d",day[local.tm_wday],local.tm_mon+1,local.tm_mday);
        snprintf(timebuf,sizeof(timebuf),"%02d:%02d",local.tm_hour,local.tm_min);
        star(61,39,19,orange);if(!baseOnly) label(223,38,40,date,ink,1);
        if(!baseOnly) label(214,116,126,timebuf,ink,-4);
        keyboardIcon(59,187);
        if(scene.count<1000)snprintf(stat,sizeof(stat),"%d",scene.count);
        else snprintf(stat,sizeof(stat),"%d,%03d",scene.count/1000,scene.count%1000);
        if(!baseOnly) label(161,198,scene.count>99999?23:scene.count>9999?29:32,stat);
        line(229,185,229,213,3,ink);
        box(251,182,24,34,12,cream,3);line(252,197,273,197,2,ink);line(263,185,263,197,2,ink);
        if(!baseOnly) label(321,198,scene.clicks>9999?22:scene.clicks>999?27:33,std::to_string(scene.clicks));
        selector();
        star(458,127,16,0xffbd19);star(424,163,9,0xffcb3e);
    }
    struct Legend {
        std::array<uint32_t,128*20> pixels{};
        lv_image_dsc_t image{};
    };
    std::map<int,Legend> caps;
    // 只把键面丝印朝向坐在对面的猫。按下的位移、弹出的提示仍使用屏幕坐标。
    void initLegends(){
        auto canvas=lv_canvas_create(lv_screen_active());
        lv_obj_add_flag(canvas,LV_OBJ_FLAG_HIDDEN);
        std::array<uint32_t,128*20> raw;
        lv_canvas_set_buffer(canvas,raw.data(),128,20,LV_COLOR_FORMAT_ARGB8888);
        Layout all;
        all.build(true);
        all.keys.push_back({-1,"NT-D",0,0,248,20});
        const char* shifted="!@#$%^&*()_+";
        for(int i=0;i<12;i++)all.keys.push_back({-2-i,std::string(1,shifted[i]),0,0,44,20});
        for(auto& k:all.keys){
            if(!k.w)continue;
            raw.fill(0);
            lv_layer_t l{};
            lv_canvas_init_layer(canvas,&l);
            layer=&l;
            if(k.scan<=-2){label(64,9,10,k.label);}
            else if(k.scan==-1){label(64,9,12,"NT-D",ink,2);}
            else if(k.scan==57){
                label(64,9,10,"STRIKE FREEDOM",ink,1);
            }else if(k.scan==331||k.scan==333||k.scan==328||k.scan==336){
                int dx=k.scan==331?-1:k.scan==333?1:0;
                int dy=k.scan==328?-1:k.scan==336?1:0;
                for(int v:{-5,5})line(64+dx*4,10+dy*4,64-dx*2+v*dy,10-dy*2+v*dx,3,ink);
            } else {
                label(64,9,k.label.size()>3?11:k.label.size()>1?12:16,k.label);
            }
            lv_canvas_finish_layer(canvas,&l);
            int x0=128,x1=0,y0=20,y1=0;
            for(int j=0;j<2560;j++)if(raw[j]>>24){
                x0=std::min(x0,j%128);x1=std::max(x1,j%128);
                y0=std::min(y0,j/128);y1=std::max(y1,j/128);
            }
            int w=x1-x0+1,h=y1-y0+1;
            assert(w>0&&h>0&&w<=k.w-2&&h<=k.h-3);
            auto& g=caps[k.scan];
            for(int y=0;y<h;y++)for(int x=0;x<w;x++)
                g.pixels[y*w+x]=raw[(y1-y)*128+x1-x];
            auto& img=g.image;
            img.header.magic=LV_IMAGE_HEADER_MAGIC;
            img.header.cf=LV_COLOR_FORMAT_ARGB8888;
            img.header.w=w;img.header.h=h;img.header.stride=w*4;
            img.data=(const uint8_t*)g.pixels.data();img.data_size=w*h*4;
            for(int j=0;j<w*h;++j)assert(g.pixels[w*h-1-j]==raw[(y0+j/w)*128+x0+j%w]);
        }
        lv_obj_delete(canvas);
        layer=nullptr;
    }
    void cap(int code,int x,int y,Color text){
        const auto& img=caps.at(code).image;
        int w=img.header.w,h=img.header.h;
        x-=w/2;y-=h/2;
        lv_area_t rect={x,y,x+w-1,y+h-1};
        lv_draw_image_dsc_t d;lv_draw_image_dsc_init(&d);d.src=&img;
        d.recolor=lv_color_hex(text);d.recolor_opa=LV_OPA_COVER;
        lv_draw_image(layer,&d,&rect);
    }
    // 按扫描码确定配色，紧凑布局的方向键与主键区相邻。
    struct Paint { Color top,bottom,edge,text; };
    inline static constexpr Paint blue{0x1885ef,0x063785,0x06204d,0xffffff},
        denim{0x547eb4,0x244a84,0x11284d,0xffffff},
        pearl{0xffffff,0xd4d3d0,0x88858c,0x252731},
        frost{0xdcdde2,0x9b9fa7,0x53585f,0x171d24},
        white{0xffffff,0xdfe7f0,0x74839b,0x093980},
        silver{0xf9fbfc,0x9da7b5,0x505763,0x10336e},
        steel{0xc9d0db,0x7a8596,0x3c4454,0x061932},
        red{0xf14152,0x970315,0x630111,0xffffff},
        gold{0xffed9e,0xe69b26,0x894311,0xb20d21},
        carbon{0x222936,0x080d16,0x030611,0x92cbff},
        blackFx{0x292e36,0x0a0c11,0x070810,0xff6269},
        darkBar{0x243348,0x070d19,0x020815,0xff5557},
        pressed{0xfffa7c,0xffc900,0xff9513,0x422300};
    struct Theme {
        Color chassis,plate,swatch1,swatch2;
        Paint letters,number,modifier,arrow,nav,fx,fxMid,space;
        bool metallic;
    };
    inline static constexpr Theme themes[]={
        {0xe9e7de,0x152238,0x0069d9,0xbc1128,silver,carbon,blue,red,gold,blackFx,blackFx,blue,true},
        {0xd3d5da,0x202c45,0x365d9d,0xf7bd4b,white,carbon,denim,gold,denim,blackFx,blackFx,denim,false},
        {0xfcfaf2,0xb92535,0xffffff,0xd41220,pearl,frost,pearl,red,pearl,frost,pearl,darkBar,false}
    };
    static constexpr unsigned themeCount=sizeof(themes)/sizeof(Theme);
    static int themeX(int i){return 61+(2*i+1)*150/themeCount;}
    static unsigned themeAt(int x){return std::min(themeCount-1,unsigned(std::max(0,x-61))*themeCount/300);}
    void surface(int x,int y,int w,int h,int r,Color top,Color bottom,bool horizontal=false){
        lv_draw_rect_dsc_t d;
        lv_draw_rect_dsc_init(&d);
        d.radius=r;
        d.bg_grad.dir=horizontal?LV_GRAD_DIR_HOR:LV_GRAD_DIR_VER;
        d.bg_grad.stops_count=2;
        for(int i=0;i<2;i++){
            auto& stop=d.bg_grad.stops[i];
            stop.color=lv_color_hex(i?bottom:top);
            stop.frac=i?255:0;stop.opa=255;
        }
        lv_area_t rect={x,y,x+w-1,y+h-1};
        lv_draw_rect(layer,&d,&rect);
    }
    void selector(){
        box(60,227,302,46,23,cream,3);
        for(unsigned i=0;i<themeCount;i++){
            int x=themeX(i);
            auto& paint=themes[i];
            if(i==scene.theme)box(x-26,230,52,40,16,0xffc33d);
            box(x-18,235,36,30,7,ink);
            surface(x-16,237,32,26,5,paint.swatch1,paint.swatch1,true);
            for(int j=0;j<22;j++)box(x+13-j,240+j,j+1,1,0,paint.swatch2);
            box(x-12,238,24,1,0,0xffffff,0,ink,170);
        }
    }
    Paint colorFor(const Key& k,const Theme& t){
        int sc=k.scan;
        if(sc==1)return red;
        if(sc==331||sc==333||sc==328||sc==336)return t.arrow;
        if(sc==57)return t.space;
        if(sc==329||sc==337||sc==335||sc==338)return t.nav;
        if(sc==339)return scene.theme==2?pearl:blackFx;
        if(scene.theme==2){
            if(sc==311||sc==15||sc==347)return red;
            if((sc>=59&&sc<=68)||sc==87||sc==88)return sc>=63&&sc<=66?t.fx:t.fxMid;
            return pearl;
        }
        if(sc==58&&scene.theme==0)return red;
        if(sc==14)return carbon;
        if(sc>=2&&sc<=13)return t.number;
        if(sc==43||k.label.size()>1)return t.modifier;
        return k.label[0]>='A'&&k.label[0]<='Z'?t.letters:silver;
    }
    void board(){
        auto& b=scene.board;
        const auto& t=themes[scene.theme];
        int x=b.x,w=b.w,top=Layout::top;
        box(x-4,top+14,w+9,143,14,0x97422a,0,ink,73);
        box(x,top+4,w,148,12,0x515968,2,0x24232a);
        box(x,top,w,147,11,t.chassis,2,0x182334);
        box(x+6,top+5,w-12,135,6,t.plate);
        if(scene.theme==2){
            for(int a:{x+25,x+w-64})for(int i=0;i<3;i++)line(a+8*i,top+145,a+8*i+6,top+142,3,0xc51c2a);
        }
        for(auto& k:b.keys){
            if(!k.w)continue;
            bool lit=k.down||scene.ms-k.hit<135||scene.ms-k.released<55;
            int y=k.y+(lit?3:0),mid=k.x+k.w/2,cy=y+(k.h-4)/2;
            Paint p=lit?pressed:colorFor(k,t);
            int r=scene.theme==2?3:4;
            box(k.x,k.y,k.w,k.h,r,p.edge);
            surface(k.x+1,y,k.w-2,k.h-3,r,p.top,p.bottom);
            surface(k.x+4,y+1,k.w-8,k.h-6,r-1,p.bottom,p.top);
            box(k.x+5,y+1,k.w-10,1,0,0xffffff,0,ink,103);
            if(t.metallic&&!lit){
                box(k.x+2,y+3,2,k.h-9,1,0xffffff,0,ink,106);
                box(k.x+k.w-4,y+3,2,k.h-9,1,0x0d1525,0,ink,67);
            }
            if(!lit&&k.w>=65){
                Color pin=scene.theme==2&&p.text!=0xffffff?0xe22338:0xd8efff;
                if(k.scan==57){
                    for(int side:{-1,1}){
                        int anchor=mid+side*64;
                        box(side<0?anchor-32:anchor,cy,33,1,0,pin);
                        for(int j=0;j<4;j++){
                            int a=anchor+side*(36+j*5);
                            line(a,cy+3,a+4,cy-3,2,pin);
                        }
                    }
                }else if(scene.theme==2){
                    for(int j=0;j<2;j++){
                        int a=k.x+5+j*4;
                        line(a,y+14,a+9,y+3,j?1:3,pin);
                    }
                }else {
                    for(int j=0;j<3;j++){
                        int a=k.x+6+j*4;
                        line(a,cy+3,a+4,cy-3,1,pin);
                    }
                    if(k.w>76)box(k.x+k.w-17,cy+3,11,1,0,pin);
                }
            }
            if(!lit&&k.scan>=2&&k.scan<=13){
                cap(-k.scan,mid-8,cy-2,scene.theme==2?0xcc2231:0xff454e);
                cap(k.scan,mid+5,cy+1,scene.theme==2?p.text:0xecf6ff);
            }else{
                cap(k.scan==57&&scene.theme==2?-1:k.scan,mid,cy,p.text);
            }
        }
    }
    void rays(int x,int y,int age){
        if(age<0||age>=190)return;
        double r=16+age*.055;
        for(int i:{-1,1}){
            line(x+i*r,y-6,x+i*(r+9),y-14,4,0xffab00);
            line(x+i*r,y+1,x+i*(r+11),y,3,0xffda20);
        }
    }
    void mouse(){
        int x=scene.mouse.x,y=scene.mouse.y;
        box(x-43,y-23,92,73,34,0x924021,0,ink,78);
        box(x-44,y-33,88,76,34,0xb99981,3);
        box(x-44,y-35,88,70,34,cream,3);
        for(int i=0;i<3;++i){
            bool active=scene.buttons[i]||scene.ms-scene.buttonAt[i]<150;
            if(i<2&&active) box(x+(i?-38:3),y+2,35,27,13,yellow);
        }
        line(x-41,y-1,x+41,y-1,2,ink);line(x,y,x,y+33,2,ink);
        box(x-6,y+5,13,21,6,scene.buttons[2]||scene.ms-scene.buttonAt[2]<145?yellow:0xc3aa95,2);
    }
    void arm(int i){
        auto p=scene.paw[i];
        double ax=i?873:643,dir=i?1:-1;
        double elbow=std::clamp(p.x+dir*65,420.,1215.);
        bool rest=p.x>=Layout::leftEdge&&!scene.strike(i);
        if(p.x<Layout::leftEdge)elbow=p.x+84;
        if(rest)elbow=p.x-dir*9;
        curve({ax,275},{ax+dir*(rest?36:65),rest?244.:247.},
              {elbow,rest?222.:p.x<Layout::leftEdge?207.:239.},{p.x,p.y-4},30,black,32);
        box(int(p.x)-18,int(p.y)-17,37,29,14,black);
        for(int n=-1;n<=1;++n)box(int(p.x)+n*12-7,int(p.y)-4,15,18,7,black);
        for(int n:{-1,1})line(p.x+n*6,p.y+7,p.x+n*6,p.y+12,2,0x503d30);
        if(auto k=scene.strike(i);k&&fabs(p.x-k->x-k->w/2)<15)
            rays(p.x,p.y+9,scene.ms-k->hit);
    }
    void decorations(){
        double s=scene.ms*.001,e=scene.energy;
        double dx=32*sin(s*3.7)+e*34*sin(13*s),dy=27*cos(s*3.7)+15*e;
        curve({956,331},{1205,350},{1270,71+dy},{1150+dx,119+dy},43,black,44);
        if(e>.2) {
            line(1152+dx,85+dy,1135+dx,72+dy,4,ink);
            line(1174+dx,78+dy,1160+dx,58+dy,4,ink);
        }
        star(1027,69,16,0xffbd15);
        // 咖啡蒸汽和猫咪眨眼
        double shift=sin(s*2.8)*10;
        curve({111,319},{78+shift,303},{148+shift,297},{122+shift,279},5,0xfffdf3);
        if(scene.ms%4090>=3920){
            for(int i=0;i<2;++i){
                int x=i?846:691;
                box(x-55,150,110,45,18,black);
                line(x-36,171,x+32,i?165:177,4,0xffe735);
            }
        }
        if(e>.08){
            double r=8+e*10;
            for(double a:{-1.,1.})for(double b:{-1.,1.})
                curve({906+a*5,55+b*r},{906+a*5,55+b*6},{906+a*6,55+b*5},{906+a*r,55+b*5},5,0xf14623,5);
        }
    }
    void badges(){
        int n=scene.bubbles.size(),pos=0;
        for(auto& b:scene.bubbles){
            double age=(scene.ms-b.birth)/680.;
            int x=1083+(pos++-(n-1)*.5)*66;
            int y=212-60*sin(age*2.35)-16*age;
            int w=b.label.size()>2?64:b.label.size()==2?57:49;
            int alpha=int(255*std::min(1.,(1.-age)*4));
            box(x-w/2,y-19,w,46,10,0xc59c74,3,ink,alpha);
            box(x-w/2,y-22,w,42,10,cream,3,ink,alpha);
            label(x,y-3,b.label.size()>2?17:b.label.size()==2?24:30,b.label,ink,0,alpha);
        }
        int offset=0;
        for(int i=0;i<3;++i) if(scene.buttons[i]||scene.ms-scene.buttonAt[i]<400){
            int x=scene.mouse.x+6,y=scene.mouse.y-64-offset;
            if(x<420&&y<=323){x=405;y=212-offset;}
            box(x-34,y-17,68,34,13,yellow,3);
            label(x,y-1,21,i==0?"LMB":i==1?"RMB":"MMB");
            rays(scene.mouse.x,scene.mouse.y+15,scene.ms-scene.buttonAt[i]);
            offset+=36;
        }
    }
    void draw(lv_layer_t* target){
        layer=target;
        lv_draw_image_dsc_t d;lv_draw_image_dsc_init(&d);d.src=&desk;
        lv_area_t area={0,0,1279,451};lv_draw_image(layer,&d,&area);
        clock();decorations();board();mouse();arm(0);arm(1);badges();
    }
};
