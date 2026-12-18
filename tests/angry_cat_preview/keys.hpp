#pragma once
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

struct Point { double x,y; };
struct Key {
    int scan;
    std::string label;
    int x,y,w,h;
    bool down=false;
    int hit=-5000;
    int released=-5000;
};
struct Layout {
    static constexpr int unit=41, leftEdge=490, top=300, height=152;
    static constexpr int width=16*unit+14;
    std::vector<Key> keys;
    int x,w;
    bool functionRow=false;
    Key* find(int sc) {
        for(auto& k:keys) if(k.scan==sc) return &k;
        return nullptr;
    }
    // 两种排布共用扫描码顺序。零宽键只显示浮标，不参与绘制、触摸和落爪。
    void build(bool six=false) {
        functionRow=six;
        x=leftEdge; w=Layout::width;
        size_t index=0;
        int row=0, visible=0;
        const int pitch=six?22:26;
        double col=0;
        auto put=[&](int sc,std::string name,double width=1) {
            if(index==keys.size())keys.push_back({sc,name,0,0,0,0});
            Key& k=keys[index++];
            assert(k.scan==sc && k.label==name);
            int right=x+w-7-int(std::round(col*unit));
            col+=width;
            int left=x+w-7-int(std::round(col*unit));
            if(!width){ k.x=k.y=k.w=k.h=0; return; }
            k.x=left+1; k.w=right-left-2;
            k.y=top+7+(!six)+(5-row)*pitch; k.h=pitch-1;
            visible++;
        };
        auto run=[&](int start,const char* chars) {
            while(*chars) put(start++,std::string(1,*chars++));
        };
        // 五排的 Esc 占用反引号位置，数字行与 Esc 连排。
        row=six?0:1;
        put(1,"Esc");
        for(int i=1;i<=12;++i)
            put(i<11?58+i:76+i,"F"+std::to_string(i),six?1:0);
        put(311,"Prt",six?2:0);put(338,"Ins",six?1:0);
        assert(col==(six?16:1));
        row=1;col=six?0:1;
        put(41,"\x60",six?1:0);run(2,"1234567890-=");put(14,"Back",2);put(339,"Del");
        assert(col==16);
        row=2;col=0;put(15,"Tab",1.5);run(16,"QWERTYUIOP[]");put(43,"\\",1.5);put(329,"PgU");
        assert(col==16);
        row=3;col=0;put(58,"Caps",1.75);run(30,"ASDFGHJKL;'");put(28,"Enter",2.25);put(337,"PgD");
        assert(col==16);
        row=4;col=0;put(42,"Shift",2.25);run(44,"ZXCVBNM,./");put(54,"Shift",1.75);
        put(328,"Up");put(335,"End");
        assert(col==16);
        row=5;col=0;put(29,"Ctrl",1.25);put(347,"Win",1.25);put(56,"Alt",1.25);
        put(57,"Space",6.25);put(312,"Alt");put(349,"Menu");put(285,"Ctrl");
        put(331,"Left");put(336,"Down");put(333,"Right");
        assert(col==16);
        put(348,"Win",0);put(70,"Scr",0);put(325,"Pau",0);put(327,"Hm",0);
        assert(visible==(six?83:68) && index==87 && index==keys.size());
        for(auto& a:keys) {
            if(a.w)assert(a.x>=x && a.x+a.w<=x+w && a.y>=top+7 && a.y+a.h<=top+139);
            for(auto& b:keys) if(&a!=&b) {
                assert(a.scan!=b.scan);
                assert(!a.w||!b.w||a.x+a.w<=b.x || b.x+b.w<=a.x || a.y+a.h<=b.y || b.y+b.h<=a.y);
            }
        }
    }
};
struct Bubble {std::string label; int birth;};
struct Scene {
    Layout board;
    int ms=0, count=1286, clicks=326, moved=-5000;
    int buttonAt[3]={-5000,-5000,-5000};
    bool buttons[3]={};
    double mx=.55,my=.5,energy=0;
    Point paw[2]={{551,293},{1015,293}}, mouse={401,362};
    std::vector<Bubble> bubbles;
    void clear() {
        for(auto& k:board.keys) {k.down=false;k.hit=k.released=-5000;}
        for(int i=0;i<3;++i) {buttons[i]=false; buttonAt[i]=-5000;}
        moved=-5000; bubbles.clear();
    }
    unsigned theme=0;
    void selectTheme(unsigned value){
        if(board.functionRow!=(value==2))board.build(value==2);
        theme=value;
    }
    void key(int scan,bool down){
        auto k=board.find(scan);
        if(!k||k->down==down) return;
        k->down=down;
        if(!down){k->released=ms;return;}
        ++count;
        k->hit=ms;
        energy=std::min(1.,energy+.28);
        std::string s=k->label;
        if(bubbles.size()>=3)bubbles.erase(bubbles.begin());
        bubbles.push_back({s,ms});
    }
    void move(double x,double y) {
        mx=std::clamp(x,0.,1.);my=std::clamp(y,0.,1.);moved=ms;
    }
    void button(int b,bool on) {
        if(on&&!buttons[b]) {++clicks;buttonAt[b]=ms;}
        buttons[b]=on;moved=ms;
    }
    bool mouseActive()const{return buttons[0]||buttons[1]||buttons[2]||ms-moved<650;}
    // 先选最近的两个落键，再按位置分爪。鼠标占用一只爪时键盘交给另一只。
    const Key* strike(int i) const {
        const Key *last=nullptr,*second=nullptr;
        for(auto& k:board.keys) {
            if(!k.w||(!k.down&&ms-k.hit>125))continue;
            if(!last || k.hit>=last->hit){second=last;last=&k;}
            else if(!second||k.hit>second->hit)second=&k;
        }
        if(!last)return nullptr;
        if(mouseActive()&&(moved>=last->hit||buttons[0]||buttons[1]||buttons[2]))return i?last:nullptr;
        if(second&&abs(last->x-second->x)>40)return (i==(last->x>second->x))?last:second;
        return (i==(last->x+last->w/2>board.x+10*Layout::unit))?last:nullptr;
    }
    void step(int dt){
        energy*=std::exp(-dt/650.);
        while(!bubbles.empty()&&ms-bubbles.front().birth>680)bubbles.erase(bubbles.begin());
        auto approach=[&](Point& p,Point to,double speed){
            double f=1-std::exp(-dt/speed);
            p.x+=(to.x-p.x)*f;p.y+=(to.y-p.y)*f;
        };
        approach(mouse,{364+mx*74,346+my*32},30);
        for(int i=0;i<2;++i) {
            const Key* k=strike(i);
            bool useMouse=i==0&&mouseActive()&&(!k||moved>k->hit||buttons[0]||buttons[1]||buttons[2]);
            Point p={i?1015.:551.,293+std::sin(ms*.004+i)*3};
            if(useMouse) {
                double offset=buttons[0]||ms-buttonAt[0]<145?18:buttons[1]||ms-buttonAt[1]<145?-18:0;
                p={mouse.x+offset,mouse.y+6};
            } else if(k) {
                p={k->x+k->w*.5,k->y+k->h*.5-16};
            }
            approach(paw[i],p,useMouse?16:k?9:65);
        }
    }
};
