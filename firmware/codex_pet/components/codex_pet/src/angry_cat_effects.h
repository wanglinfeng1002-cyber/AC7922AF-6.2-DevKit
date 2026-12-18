/* 黑猫工位的表情和键帽动效。所有位置均为 1280×452 的逻辑坐标。 */
#define EMBER RGB(0xf73517)
#define HONEY RGB(0xff950a)
static void flame(int x,int y,int size,float t)
{
    for(int i=0;i<size;i++){
        int w=(size-i)*2/5;
        int u=x+(int)(i*sinf(t+i*.19f)*.19f);
        box(u-w,y-i,2*w+1,1,0,i<size/2?EMBER:HONEY,256);
        if(i<size/2)box(u-w/2,y-i,w+1,1,0,SUN,256);
    }
    box(x-size*2/5,y-size/4,size*4/5,size/2+2,size/4,EMBER,256);
    box(x-size/5,y-size/4,size*2/5,size/3,size/6,SUN,256);
}
/* 用精灵坐标系的整数三角形绘制爆炸光芒，限制到键盘上沿。 */
static void flash_triangle(int x0,int y0,int x1,int y1,int x2,int y2,uint16_t color,int alpha)
{
    int low=y0,high=y0;
    if(y1<low)low=y1;if(y2<low)low=y2;
    if(y1>high)high=y1;if(y2>high)high=y2;
    int xs[]={x0,x1,x2,x0},ys[]={y0,y1,y2,y0};
    for(int y=low;y<high&&y<288;y++){
        int left=CW,right=-1;
        for(int j=0;j<3;j++){
            int a=ys[j],b=ys[j+1];
            if((a<=y)==(b<=y))continue;
            int x=xs[j]+(xs[j+1]-xs[j])*(y-a)/(b-a);
            if(x<left)left=x;
            if(x>right)right=x;
        }
        if(left<=right)box(left,y,right-left+1,1,0,color,alpha);
    }
}
static void impact(int x,int y,int radius,int alpha)
{
    static const int unit[12][2]={{100,0},{87,50},{50,87},{0,100},{-50,87},{-87,50},
        {-100,0},{-87,-50},{-50,-87},{0,-100},{50,-87},{87,-50}};
    for(int pass=0;pass<2;pass++)for(int i=0;i<12;i++){
        int u=unit[i][0],v=unit[i][1];
        int r=radius-(i%3)*6-pass*11;
        int b=pass?17:20;
        flash_triangle(x+u*r/100,y+v*r/100,x+(u*17-v*b)/100,y+(v*17+u*b)/100,
            x+(u*17+v*b)/100,y+(v*17-u*b)/100,pass?SUN:EMBER,alpha);
    }
}
static void popup_key(int id,int x,int y,int scale,int alpha,int main_key)
{
    const CatGlyph *g=glyphs+id;
    // 长键名沿水平方向收窄，保持三个键帽之间的间隔。
    int gw=(g->w>40?40:g->w)*scale/100,gh=g->h*scale/100;
    int w=gw+scale*21/100,h=scale*58/100;
    if(w<h)w=h;
    int depth=scale*8/100,r=scale*12/100;
    int a=x-w/2,b=y-h/2;
    uint16_t side=role==RABBIT?RGB(0x9d6ae1):stage>=2?HONEY:RGB(0xc79261);
    if(main_key&&stage>=2)panel(a-3,b-3,w+6,h+depth+6,r+2,SUN,alpha);
    panel(a,b+depth,w,h,r,side,alpha);
    panel(a,b,w,h,r,PAPER,alpha);
    box(a+8,b+4,w-16,3,1,RGB(0xffffff),alpha);
    uint16_t ink=role==RABBIT?RGB(0x36164e):INK;
    if(gw<=0||gh<=0)return;
    int gx0=x-gw/2,gy0=y-gh/2;
    for(int row=0;row<gh;row++){
        int yy=gy0+row;
        if(yy<0||yy>=CH)continue;
        const unsigned char *p=cat_data+g->off+(row*g->h/gh)*g->w;
        uint16_t *d=dst+yy*CW;
        for(int col=0;col<gw;col++){
            int xx=gx0+col;
            if(xx<0||xx>=CW)continue;
            int opacity=(p[col*g->w/gw]*alpha)>>8;
            if(opacity)d[xx]=blend(d[xx],ink,opacity);
        }
    }
}
static int popup_y(int slot,int age)
{
    // 错开三个键帽的弹跳相位，出发时回到同一组基准位置。
    int t=(age+slot*70)%320;
    int height=age>530?10*(POPUP_HOLD-age)/120:10;
    return CH/2+slot*6-height*4*t*(320-t)/(320*320);
}
static void key_popups(void)
{
    advance_popups();
    for(int i=0;i<nFlights;i++){
        const KeyFlight *f=flights+i;
        int t=(now-f->start)*256/POPUP_FLIGHT;
        int travel=t*(512-t)/256;
        int x=CW/2-f->slot*POPUP_PITCH+f->dx*travel/256;
        int y=popup_y(f->slot,POPUP_HOLD)-f->rise*t*(416-t)/40960;
        int scale=(100-8*f->slot)*(256-t/2)/256;
        if(t>36&&t<160){
            int dx=f->dx/6;
            stroke(x-dx,y+24,x-2*dx,y+34,1,HONEY);
            stroke(x-dx+8,y+23,x-2*dx+8,y+31,1,SUN);
        }
        popup_key(BADGE_BASE+f->key,x,y,scale,(256-t)*(256-t)/256,0);
    }
    if(!nRecent)return;
    int age=now-popup_at;
    // 最新键从下方弹入中线，之前的键帽向左滑动一格。
    int u=age<110?110-age:0;
    int shift=24*u*u/(110*110);
    int x=CW/2+(nRecent>1?u*7/110:0),y=popup_y(0,age)+u*30/110;
    int scale=age<110?60+age/2:age<230?115-(age-110)/8:100;
    if(age<230){
        if(stage>=2)impact(x,y,46+stage*4+age/25,(230-age)*190/230);
        for(int j=-1;j<=1;j+=2){
            int px=x+j*(40+age/7),py=y-18-age/10;
            sparkle(px,py,3+stage+(230-age)/52);
        }
    }
    for(int i=0;i<nRecent-1;i++){
        int slot=nRecent-1-i;
        popup_key(BADGE_BASE+recent[i],x-slot*POPUP_PITCH+shift,
                  popup_y(slot,age),100-8*slot+shift*8/POPUP_PITCH,256,0);
    }
    popup_key(BADGE_BASE+recent[nRecent-1],x,y,scale,
              256,1);
}

/* 只在表情变化时解开一张索引图。多留四周余量，落爪时移动整个头部，
 * 保持时钟和键盘静止。表情外沿用原画相邻的纸面纹理。 */
enum { FACE_STRIDE=672, FACE_ROWS=BOARD_Y+32, FG_MAX_SPANS=12, TAIL_MAX_W=160 };
static uint16_t bg_layer[BOARD_Y][FACE_STRIDE];
static ArmSpan bg_span[BOARD_Y];
static uint16_t fg_layer[FACE_ROWS][FACE_STRIDE];
static uint8_t fg_mask[FACE_ROWS][(FACE_STRIDE+7)/8];
static ArmSpan fg_spans[FACE_ROWS][FG_MAX_SPANS];
static uint8_t fg_count[FACE_ROWS];
static uint16_t tail_pixels[BOARD_Y][TAIL_MAX_W];
static ArmSpan tail_span[BOARD_Y];
static ArmSpan face_bounds[FACE_ROWS];
static int face_origin;
static ArmSpan chest_edge[FACE_ROWS];

static inline void fg_put(int y,int x,uint16_t c)
{
    if((unsigned)y>=FACE_ROWS || (unsigned)x>=FACE_STRIDE)return;
    fg_layer[y][x]=c;
    fg_mask[y][x>>3]|=(uint8_t)(1u<<(x&7));
}
static inline int fg_has(int y,int x)
{
    return (fg_mask[y][x>>3]>>(x&7))&1;
}
static void paint_head(int dx,int dy)
{
    if(dx<-12)dx=-12; else if(dx>12)dx=12;
    if(dy<-15)dy=-15; else if(dy>16)dy=16;
    static const int centers[]={755,738,748,777,742};
    static const int heads[]={755,751,769,754,753};
    static const int widths[]={504,488,510,580,644};
    static int cached=-1;
    int id=role*4+stage-1;
    int w=faces[role][stage-1].w,h=faces[role][stage-1].h;
    int width=widths[role],left=centers[role]-width/2;
    int x_origin=left-12,length=width+24;
    arm_dx=dx;arm_dy=dy;face_origin=x_origin+dx;
    if(cached!=id){
        const unsigned char *map=cat_data+faces[role][stage-1].offset;
        uint16_t colors[256];
        memcpy(colors,map,sizeof(colors));map+=sizeof(colors);
        memset(fg_mask,0,sizeof(fg_mask));
        /* 区间包含两端，{0,0} 会把一个黑像素写到屏幕左侧。 */
        for(int y=0;y<BOARD_Y;y++)tail_span[y]=(ArmSpan){0,-1};
        for(int y=0;y<FACE_ROWS;y++)face_bounds[y]=(ArmSpan){CW,0};

        /* 1. 构造静止擦除层 bg_layer（仅覆盖原静止角色位置，外围真实背景 100% 保持静止不动）。 */
        int l=role==CAPYBARA?517:role==SHIBA?520:role==RABBIT?422:role==CAT?526:506;
        int r=role==CAPYBARA?923:role==SHIBA?903:role==RABBIT?1045:role==CAT?1000:950;
        for(int y=0;y<BOARD_Y;y++){
            uint16_t paper[48];
            for(int x=0;x<48;x++){
                int k=(x+y/6)%48;
                paper[x]=base[y*CW+392+(k<24?k:47-k)];
            }
            uint16_t *line=bg_layer[y];
            int bottom=role==RABBIT && y>238?(y-238)/2:0;
            int lo=width,hi=-1;
            /* 柴犬右侧独立抠出纯毛绒尾巴前景（避开 y<126 右上动效短线与纸飞机虚线，左根延至 x=890 藏入围巾后）。 */
            int tlo=CW,thi=-1;
            if(role==SHIBA && y>=110 && y<=278){
                int xmax=y<126?1004:1038;
                int gap=0;
                for(int px=890;px<=xmax;px++){
                    uint16_t p=base[y*CW+px];
                    int r5=(p>>11)&31,b5=p&31;
                    if(r5>=b5+3 && r5>6){
                        if(tlo==CW)tlo=px;
                        thi=px;
                        gap=0;
                    }else if(tlo!=CW && ++gap>20 && px>980)break;
                }
                if(thi-tlo>=5){
                    if(tlo>890)tlo--;
                    if(thi<xmax)thi++;
                    int tw=thi-tlo+1;
                    if(tw>TAIL_MAX_W){tw=TAIL_MAX_W;thi=tlo+tw-1;}
                    tail_span[y]=(ArmSpan){tlo,thi};
                    memcpy(tail_pixels[y],base+y*CW+tlo,tw*2);
                }else tlo=CW,thi=-1;
            }
            for(int x=0;x<width;x++){
                int px=left+x;
                uint16_t bg=base[y*CW+px];
                uint16_t fill=paper[(x+12)%48];
                int in_tail=(thi>=tlo && px>=tlo-2 && px<=thi+2);
                int in_body=(px>=l-16 && px<=r+16 && !(role==SHIBA && px>=903));
                uint16_t out=bg;
                if(in_tail){
                    /* 尾巴原位背后用柔和天空色填平，边缘 2px 过渡。 */
                    int te=px<tlo?tlo-px:px>thi?px-thi:0;
                    out=te?blend(fill,bg,te*96):fill;
                }else if(in_body){
                    int edge=px<l?l-px:px>r?px-r:0;
                    if(px<565 || px>900)edge+=bottom;
                    out=edge>=16?bg:edge<=0?fill:blend(fill,bg,edge*16);
                }
                line[x]=out;
                if(out!=bg || in_body || in_tail){
                    if(x<lo)lo=x;
                    if(x>hi)hi=x;
                }
            }
            bg_span[y]=hi>=lo?(ArmSpan){lo,hi}:(ArmSpan){0,-1};
        }

        /* 2. 构造纯前景人物层 fg_layer（仅包含肩胸补全 + 透明抠像怒气头 + 熊猫领带，零背景像素）。 */
        for(int y=16+231;y<FACE_ROWS;y++){
            static const struct { int center,radius,bib; uint16_t fur,belly,edge; } body[]={
                {755,154,95,RGB(0x211b17),RGB(0x261f1a),RGB(0x160f0b)},
                {728,159,96,RGB(0xeb9439),RGB(0xffcb88),RGB(0x552d14)},
                {745,179,119,RGB(0x402e25),RGB(0xffeedb),RGB(0x21160f)},
                {727,152,101,RGB(0xff9631),RGB(0xffebc7),RGB(0x60260c)},
                {741,146,99,RGB(0x5e1296),RGB(0x842aba),RGB(0x290448)}
            };
            int rise=BOARD_Y+32-y;
            int half=body[role].radius-rise*rise/72;
            chest_edge[y]=face_bounds[y]=(ArmSpan){body[role].center-half,body[role].center+half};
            int bib=body[role].bib-rise*rise/134;
            for(int bx=-half;bx<=half;bx++){
                int px=body[role].center+bx;
                int dist=abs(bx);
                uint16_t c=dist>half-4?body[role].edge:
                           dist>bib?body[role].fur:body[role].belly;
                if(dist<=half-4){
                    uint16_t texture=base[(282+y%14)*CW+px];
                    c=blend(c,texture,14);
                    if(dist>half-12)c=blend(c,body[role].edge,40);
                }
                fg_put(y,px-x_origin,c);
            }
        }
        int start=16+(role==CAPYBARA?53:5);
        int head_off=12+heads[role]-left-w/2;
        for(int y=0;y<h && y+start<FACE_ROWS;y++){
            int sy=y+start;
            ArmSpan *span=face_bounds+sy;
            for(int x=0;x<w;x++){
                int c=*map++;
                if(!c)continue;
                fg_put(sy,head_off+x,colors[c]);
                int px=heads[role]-w/2+x;
                if(px<span->lo)span->lo=px;
                if(px>span->hi)span->hi=px;
            }
        }
        /* 熊猫的领带在源图下边缘被裁断，仅延续不透明领带前景像素到键盘后面。 */
        if(role==PANDA){
            int bottom=start+h-(stage==4?16:8);
            int col=12+heads[role]-left-68;
            for(int j=bottom+1;j<FACE_ROWS;j++){
                ArmSpan *span=face_bounds+j;
                for(int x=0;x<136;x++){
                    int cx=col+x;
                    if(!fg_has(bottom,cx))continue;
                    fg_put(j,cx,fg_layer[bottom][cx]);
                    int px=x_origin+cx;
                    if(px<span->lo)span->lo=px;
                    if(px>span->hi)span->hi=px;
                }
            }
        }
        /* 预编译每行连续不透明段，渲染抖动帧时直接块 memcpy。 */
        for(int y=0;y<FACE_ROWS;y++){
            int cnt=0,x=0;
            while(x<length){
                while(x<length && !fg_has(y,x))x++;
                if(x>=length)break;
                int s0=x;
                while(x<length && fg_has(y,x))x++;
                if(cnt<FG_MAX_SPANS)fg_spans[y][cnt++]=(ArmSpan){s0,x-1};
                else{cnt=255;break;}
            }
            fg_count[y]=(uint8_t)cnt;
        }
        cached=id;
    }

    /* 3. 每帧合成：先贴静止擦除底图 -> 再画柴犬独立纯尾巴摆动 -> 最后按 (dx,dy) 贴纯前景人物。 */
    int wag=role==SHIBA?(int)((stage+1)*2*sinf((now%600000)*.001f*(5+stage*2))):0;
    for(int y=0;y<BOARD_Y;y++){
        /* (a) 静止擦除底图（不随 dx/dy 偏移） */
        ArmSpan bs=bg_span[y];
        if(bs.hi>=bs.lo)
            memcpy(dst+y*CW+left+bs.lo,bg_layer[y]+bs.lo,(bs.hi-bs.lo+1)*2);
        /* (b) 柴犬纯尾巴独立摆动（不带任何蓝天白云） */
        if(role==SHIBA && tail_span[y].hi>=tail_span[y].lo){
            int shift=wag*(284-y)/209;
            int tx0=tail_span[y].lo+shift;
            int tw=tail_span[y].hi-tail_span[y].lo+1;
            int src=0;
            if(tx0<0){src=-tx0;tw-=src;tx0=0;}
            if(tx0+tw>CW)tw=CW-tx0;
            if(tw>0)memcpy(dst+y*CW+tx0,tail_pixels[y]+src,tw*2);
        }
        /* (c) 纯前景人物按 (dx,dy) 独立抖动叠加 */
        int sy=16+y-dy;
        uint8_t cnt=fg_count[sy];
        if(cnt!=255){
            for(int k=0;k<cnt;k++){
                ArmSpan sp=fg_spans[sy][k];
                int dx0=x_origin+sp.lo+dx;
                int len=sp.hi-sp.lo+1;
                int src=sp.lo;
                if(dx0<0){src-=dx0;len+=dx0;dx0=0;}
                if(dx0+len>CW)len=CW-dx0;
                if(len>0)memcpy(dst+y*CW+dx0,fg_layer[sy]+src,len*2);
            }
        }else{
            for(int x=0;x<length;x++){
                if(!fg_has(sy,x))continue;
                int px=x_origin+x+dx;
                if((unsigned)px<CW)dst[y*CW+px]=fg_layer[sy][x];
            }
        }
    }
}
static void steam_puff(int x,int y,int r)
{
    for(int k=0;k<2;k++){
        int a=r-k*2;
        uint16_t c=k?PAPER:INK;
        box(x-a,y-a,2*a,2*a,a,c,256);
        box(x-2*a,y-a/2,2*a,2*a,a,c,256);
        box(x,y-a/2,2*a,2*a,a,c,256);
    }
}
static void angry_character(int nod)
{
    float t=(now%600000)*.001f;
    uint32_t age=now-last_key;
    int kick=age<210?(int)(sinf(age*.015f)*(2+stage)):0;
    int dx=(int)(sinf(t*(6+stage*3))*(stage-1)*energy*2);
    int dy=kick+(int)(2*sinf(t*4));
    if(bursting){
        dx+=(int)(4*cosf(t*27));
        dy-=(int)(6*sinf((now-burst_at)*.00349f));
    }
    /* 点头与抖动共用前景位移，表情配饰、肩胸遮挡和脸使用同一坐标。 */
    dy+=nod;
    paint_head(dx,dy);
    dy=arm_dy;
    if(role==CAPYBARA){
        // 独立的橘子沿抛物线跳起，落回毛巾上。
        int x=750+dx+(int)(energy*9*sinf(t*9)),y=34+dy;
        if(bursting){
            float u=(now-burst_at)/900.f;
            y-=(int)(112*u*(1-u));x+=(int)(32*sinf(6.283f*u));
        }
        for(int j=6;j<65;j++)for(int i=684;i<791;i++){
            uint16_t p=base[j*CW+i];
            int g=(p>>5)&63,b=p&31;
            if((g>43 && b>14) || (j>51&&(i<693||i>774 || (i-731)*(i-731)+(j-45)*(j-45)*4>1540)))continue;
            int yy=y+j-31;
            if(yy>=0)dst[yy*CW+x+i-729]=p;
        }
    }else if(role==RABBIT){
        for(int side=-1;side<=1;side+=2){
            int x=753+side*182+dx,y=(stage==4?155:159)+dy;
            sparkle(x,y,7+stage+(int)(3*sinf(t*8)));
            if(stage>=3)for(int j=-1;j<=1;j++){
                int px=x+side*44,py=y+j*30;
                stroke(px,py,px+22*side,py-8,3,HONEY);
                stroke(px+22*side,py-8,px+15*side,py+4,3,SUN);
                stroke(px+15*side,py+4,px+40*side,py+j*9,2,SUN);
            }
        }
    }else if(role==SHIBA){
        if(stage>1)rays(1050,103,age);
    }else if(role==PANDA && stage>=2){
        for(int side=-1;side<=1;side+=2){
            int x=739+side*238;
            stroke(x,170,x+side*12,159,2,HONEY);
            stroke(x,182,x+side*16,182,2,HONEY);
        }
    }
    if(stage>=3){
        int cx=role==RABBIT?744:741;
        for(int side=-1;side<=1;side+=2){
            int rise=(now/9+(side>0?47:0))%88;
            int x=cx+side*(227+rise/3),y=115-rise;
            if(role!=RABBIT)steam_puff(x,y,6+rise/11);
            if(stage==4 && role!=RABBIT){
                flame(cx+side*169,48+(int)(5*cosf(t*8)),29+kick,t*9);
                flame(cx+side*214,104-rise/2,20+kick,t*10);
            }
        }
    }
    if(bursting){
        int reach=(now-burst_at)/9;
        for(int j=0;j<12;j++){
            float a=j*.523599f;
            int x=745+(int)((232+reach)*cosf(a)),y=148+(int)((105+reach)*sinf(a));
            if(y<278&&y>10 && (x<650||x>865||y<80))sparkle(x,y,10-reach/11);
        }
    }
}
