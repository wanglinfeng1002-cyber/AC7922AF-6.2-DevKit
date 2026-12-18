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
        int x=CW/2-f->slot*POPUP_PITCH+f->dx*t/256;
        int y=popup_y(f->slot,POPUP_HOLD)-f->rise*t*(416-t)/40960;
        int scale=(100-8*f->slot)*(256-t/2)/256;
        if(t>36&&t<160){
            int dx=f->dx/6;
            stroke(x-dx,y+24,x-2*dx,y+34,1,HONEY);
            stroke(x-dx+8,y+23,x-2*dx+8,y+31,1,SUN);
        }
        popup_key(BADGE_BASE+f->key,x,y,scale,256-t,0);
    }
    if(!nRecent)return;
    int age=now-popup_at;
    // 最新键从下方弹入中线，之前的键帽向左滑动一格。
    int u=age<110?110-age:0;
    int shift=POPUP_PITCH*u*u/(110*110);
    int x=CW/2,y=popup_y(0,age)+u*30/110;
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
              nRecent>1 && age<60?age*256/60:256,1);
}

/* 只在表情变化时解开一张索引图。多留四周余量，落爪时移动整个头部，
 * 保持时钟和键盘静止。表情外沿用原画相邻的纸面纹理。 */
enum { FACE_STRIDE=672, FACE_ROWS=BOARD_Y+32 };
static uint16_t face_layer[FACE_ROWS][FACE_STRIDE];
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
    if(cached!=id){
        const unsigned char *map=cat_data+faces[role][stage-1].offset;
        uint16_t colors[256];
        memcpy(colors,map,sizeof(colors));map+=sizeof(colors);
        for(int y=0;y<FACE_ROWS;y++){
            // 在采样条两端反向取样，避免硬边。
            int sy=y<16?16-y:y-16;
            if(sy>=BOARD_Y)sy=BOARD_Y-1;
            // 纸面按 48 像素周期平铺，只有轮廓过渡带需要混色。
            uint16_t *line=face_layer[y];
            int length=width+24,origin=left-12;
            for(int x=0;x<48;x++){
                int k=(x+sy/6)%48;
                line[x]=base[sy*CW+392+(k<24?k:47-k)];
            }
            for(int x=48;x<length;x*=2)
                memcpy(line+x,line,2*(length-x<x?length-x:x));
            int l=role==CAPYBARA?517:role==SHIBA?520:role==RABBIT?422:role==CAT?526:506;
            int r=role==CAPYBARA?923:role==SHIBA?903:role==RABBIT?1045:role==CAT?1000:950;
            int bottom=role==RABBIT && sy>238?(sy-238)/2:0;
            for(int x=0;x<length;x++){
                int px=origin+x;
                if(px>=l && (!bottom||px>=565) && px<=r && (!bottom||px<=900) &&
                   !(role==SHIBA && px==903)){
                    x=(bottom?900:role==SHIBA?902:r)-origin;
                    continue;
                }
                int edge=px<l?l-px:px>r?px-r:0;
                if(px<565 || px>900)edge+=bottom;
                uint16_t bg=base[sy*CW+px];
                line[x]=edge>=16 || (role==SHIBA && px>=903)?bg:blend(line[x],bg,edge*16);
            }
        }
        int start=16+(role==CAPYBARA?53:5);
        for(int y=0;y<h && y+start<FACE_ROWS;y++){
            uint16_t *d=face_layer[y+start]+12+heads[role]-left-w/2;
            for(int x=0;x<w;x++){
                int c=*map++;
                if(c)d[x]=colors[c];
            }
        }
        cached=id;
    }
    int wag=role==SHIBA?(int)((stage+1)*2*sinf((now%600000)*.001f*(5+stage*2))):0;
    for(int y=0;y<BOARD_Y;y++){
        const uint16_t *row=face_layer[16+y-dy]+12;
        if(role==SHIBA && y>75 && y<284){
            int shift=wag*(284-y)/209;
            int join=948-left;
            memcpy(dst+y*CW+left,row-dx,join*2);
            for(int j=0;j<36;j++)
                dst[y*CW+948+j]=row[join+j-dx-(shift-dx)*j/36];
            memcpy(dst+y*CW+984,row+join+36-shift,(width-join-36)*2);
        }else memcpy(dst+y*CW+left,row-dx,width*2);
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
static void angry_character(void)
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
    paint_head(dx,dy);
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
