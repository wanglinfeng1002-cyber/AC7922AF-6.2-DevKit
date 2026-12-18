/* 五只角色的卡通胖短臂与软萌云朵肉爪引擎（人物保持静止，手臂自然贴桌生长）。
 * 设计要点：
 * 1. 低肩贴体肩袖：肩根宽厚圆润并随伸展方向微调切入角，自然融进躯干与围巾后方。
 * 2. 胖短臂变径截面：肩根宽厚 -> 中段饱满 -> 腕部柔收，避免细长水管感。
 * 3. 贴桌自然弧线：上缘不耸高于肩线，跨身时贴胸下以柔和微笑弧绕出。
 * 4. 整臂+云朵肉爪统一先描边后填色，带柔和桌面接触阴影、毛绒柔光与柴犬白手套过渡。 */
#pragma once

typedef struct {
    int left,right,root;       /* 左右肩根基点（贴近胸侧） */
    int rest_l,rest_r;         /* 对称短萌待机落爪 x */
    int shoulder,mid,wrist;    /* 胖短臂三段半径：肩根 / 中段 / 近腕 */
    int palm;                  /* 肉爪半宽 */
    int glove;                 /* 1=腕部带圆弧白手套过渡（柴犬） */
    uint16_t edge,fur,pad,shadow,glint;
} ArmStyle;

static const ArmStyle arm_style[ROLE_COUNT]={
    [CAT]     ={636,876,270,592,916, 30,24,18,22,0, RGB(0x120d0c),FUR,         RGB(0x322724),RGB(0x1b1513),RGB(0x52433d)},
    [CAPYBARA]={614,826,272,566,874, 32,26,20,23,0, RGB(0x5d2f14),RGB(0xf29b3e),RGB(0xffb558),RGB(0xd47528),RGB(0xffcc78)},
    [PANDA]   ={604,850,266,556,898, 34,28,22,25,0, RGB(0x21140f),RGB(0x3f2a22),RGB(0x473028),RGB(0x2d1d16),RGB(0x5e4335)},
    [SHIBA]   ={628,814,266,574,868, 31,25,19,22,1, RGB(0x5d2817),RGB(0xfb912b),RGB(0xffeed6),RGB(0xd6621a),RGB(0xffbc58)},
    [RABBIT]  ={624,834,266,574,884, 30,24,18,21,0, RGB(0x3a184c),RGB(0xfff1ee),RGB(0xfff7f5),RGB(0xebb5ce),RGB(0xffffff)}
};

static int shoulder_lean; /* 保持为 0，人物与背景全程静止不动。 */
static int arm_clamp(int x,int lo,int hi){return x<lo?lo:x>hi?hi:x;}
static int role_rest_x(unsigned r,int i){return i?arm_style[r].rest_r:arm_style[r].rest_l;}

/* 保留空实现以兼容测试入口，不再平移人物或背景像素。 */
__attribute__((unused)) static void lean_to_key(int index,int dt)
{
    (void)index;(void)dt;
    shoulder_lean=0;
}

enum { ARM_STEPS=64, ARM_R=40 };
static uint8_t arm_radius[ARM_R+1][ARM_R+1];
static void arm_radii(void)
{
    if(arm_radius[1][0])return;
    for(int r=1;r<=ARM_R;r++){
        int w=r;
        for(int j=0;j<=r;j++){
            while(w*w+j*j>r*r)w--;
            arm_radius[r][j]=w;
        }
    }
}

/* 躯干与围巾始终挡在双臂上段前面，五只角色统一使用真实轮廓。 */
enum { COLLAR_TOP=158 };
static ArmSpan hidden_arm[BOARD_Y-COLLAR_TOP];
static void arm_span(ArmSpan line,int y,uint16_t color,int alpha)
{
    if(!line.hi)return;
    if(y>=COLLAR_TOP && y<BOARD_Y){
        int j=y-COLLAR_TOP;
        ArmSpan h=hidden_arm[j];
        if(arm_mood && h.hi && h.lo<=line.hi && h.hi>=line.lo){
            // 围巾末端和身体可能分离，复用表情层的实心段，透明处仍能看到手臂。
            int row=16+y-arm_dy;
            int x=line.lo;
            if(fg_count[row]==255){
                while(x<=line.hi){
                    int start=x;
                    while(x<=line.hi && ((unsigned)(x-face_origin)>=FACE_STRIDE ||
                          !fg_has(row,x-face_origin)))x++;
                    if(x>start)box(start,y,x-start,1,0,color,alpha);
                    x++;
                }
                return;
            }
            for(int k=0;k<fg_count[row] && x<=line.hi;k++){
                ArmSpan f=fg_spans[row][k];
                int lo=face_origin+f.lo,hi=face_origin+f.hi;
                if(hi<x)continue;
                if(lo>line.hi)break;
                if(lo>x)box(x,y,lo-x,1,0,color,alpha);
                x=hi+1;
            }
            if(x<=line.hi)box(x,y,line.hi-x+1,1,0,color,alpha);
            return;
        }
        if(h.hi && h.lo<=line.hi && h.hi>=line.lo){
            if(line.lo<h.lo)box(line.lo,y,h.lo-line.lo,1,0,color,alpha);
            if(line.hi>h.hi)box(h.hi+1,y,line.hi-h.hi,1,0,color,alpha);
            return;
        }
    }
    box(line.lo,y,line.hi-line.lo+1,1,0,color,alpha);
}

/* 三段式胖短臂半径曲线：肩根饱满融体 -> 中段圆润有肉感 -> 近腕顺滑收口。 */
static int plush_radius(const ArmStyle *s,int k,int stretch,int inset)
{
    int r;
    if(k<=22){
        /* 0..22: 肩根 -> 中段，平滑过渡 */
        int u=22-k;
        r=s->mid+(s->shoulder-s->mid)*u*u/(22*22);
    }else{
        /* 22..64: 中段 -> 腕部，柔和圆鼓收束 */
        int t=k-22;
        int span=ARM_STEPS-22;
        int ease=t*t/span;
        r=s->mid-(s->mid-s->wrist)*ease/span;
    }
    /* 极远伸时仅在中段略微收 1..3 px，始终保持肉嘟嘟而非铁丝。 */
    if(stretch>160 && k>12 && k<ARM_STEPS-6){
        int slim=arm_clamp((stretch-160)/85,0,3);
        int belly=k<36?(k-12)*256/24:(ARM_STEPS-6-k)*256/(ARM_STEPS-42);
        r-=slim*belly/256;
    }
    r-=inset;
    return arm_clamp(r,1,ARM_R);
}

/* 扫描线合并绘制整臂单层（描边/阴影/毛色/高光），保证内部零自交叠加痕迹。 */
static void arm_layer(const Position *path,const ArmStyle *s,const uint8_t *segment,
                      int stretch,int inset,int dy,int k_min,int k_max,uint16_t color,int alpha)
{
    static ArmSpan rows[3][CH];
    int top=CH,bottom=-1;
    if(k_min<0)k_min=0;
    if(k_max>ARM_STEPS)k_max=ARM_STEPS;
    for(int k=k_min;k<=k_max;k++){
        int x=path[k].x,y=path[k].y+dy;
        int r=plush_radius(s,k,stretch,inset);
        int a=arm_clamp(y-r,0,CH-1),b=arm_clamp(y+r,0,CH-1);
        /* 键帽只在爪尖附近让位。按离掌心的像素距离渐退，保留跨身前臂整段轮廓。 */
        if(k>=ARM_STEPS/2){
            int d=abs(x-path[ARM_STEPS].x);
            int limit=path[ARM_STEPS].y+20-inset+arm_clamp(d-s->palm-8,0,64);
            if(b>limit)b=limit;
        }
        if(a<top)top=a;
        if(b>bottom)bottom=b;
        ArmSpan *part=rows[segment[k]];
        for(int j=a;j<=b;j++){
            int w=arm_radius[r][abs(j-y)];
            if(!part[j].hi || part[j].lo>x-w)part[j].lo=x-w;
            if(part[j].hi<x+w)part[j].hi=x+w;
        }
    }
    for(int y=top;y<=bottom;y++){
        ArmSpan a=rows[0][y],b=rows[1][y],c=rows[2][y];
        rows[0][y]=rows[1][y]=rows[2][y]=(ArmSpan){0,0};
        if(a.lo>b.lo){ArmSpan t=a;a=b;b=t;}
        if(b.lo>c.lo){ArmSpan t=b;b=c;c=t;}
        if(a.lo>b.lo){ArmSpan t=a;a=b;b=t;}
        if(a.hi>=b.lo){
            b.lo=a.lo;if(b.hi<a.hi)b.hi=a.hi;
        }else arm_span(a,y,color,alpha);
        if(b.hi>=c.lo){
            c.lo=b.lo;if(c.hi<b.hi)c.hi=b.hi;
        }else arm_span(b,y,color,alpha);
        arm_span(c,y,color,alpha);
    }
}

/* 软萌云朵肉爪：饱满圆掌 + 中趾略圆凸的三瓣萌趾，彻底告别三齿钉耙感。 */
static void paw_cloud(const ArmStyle *s,int x,int y,int grip,int pressed,int inset,
                      int dy,uint16_t color,int alpha)
{
    int w=s->palm+(grip?1:0)-inset;
    int drop=(grip && mask?2:0)+(pressed?1:0)+dy;
    int palm_h=27-2*inset-(pressed?1:0);
    int mid_r=arm_clamp((s->palm+4)/3,7,10)-inset;
    int side_r=arm_clamp((s->palm+1)/3,6,9)-inset;
    int spread=arm_clamp(s->palm-side_r-2,8,14);
    if(w<4)w=4;
    if(mid_r<2)mid_r=2;
    if(side_r<2)side_r=2;
    /* 圆滚滚的主掌 */
    box(x-w,y-17+drop+inset,2*w+1,palm_h,arm_clamp(14-inset,3,15),color,alpha);
    /* 中央主趾圆润微凸，左右侧趾略收高 2px，呈现真正的动物小肉爪 */
    box(x-mid_r,y-1+drop+inset,mid_r*2+1,15-2*inset,mid_r,color,alpha);
    for(int d=-1;d<=1;d+=2)
        box(x+d*spread-side_r,y-3+drop+inset,side_r*2+1,14-2*inset,side_r,color,alpha);
}

/* 爪背柔光与精致短趾缝（不覆盖中心点 (x, y)，确保 pad 中心色清晰准确）。 */
static void paw_finish(const ArmStyle *s,int x,int y,int grip,int pressed,int front)
{
    int drop=(grip && mask?2:0)+(pressed?1:0);
    int spread=arm_clamp((s->palm-5)/2,6,9);
    uint16_t hi=blend(front?s->pad:blend(s->pad,s->edge,12),PAPER,62);
    /* 爪背上方一条弯月柔光 */
    box(x-s->palm/2+1,y-13+drop,s->palm-2,4,2,hi,165);
    /* 两条圆润短趾缝，勾勒萌爪轮廓而不生硬 */
    for(int d=-1;d<=1;d+=2){
        int tx=x+d*spread;
        stroke(tx,y+6+drop,tx+d,y+10+drop,1,s->edge);
    }
}

/* 静态底图已合并背景。以下取面颊、围巾和躯干外轮廓，尾巴与远端饰物留在身后。 */
typedef struct { int16_t y,left,right; } BodyEdge;
static const BodyEdge *body_outline(unsigned r)
{
    static const BodyEdge cat[]={
        {130,540,975},{180,534,978},{220,552,959},{235,573,940},{245,595,921},
        {250,611,907},{254,624,896},{258,639,881},{260,638,874},
        {265,633,877},{275,625,883},{285,618,889},{299,610,896}};
    static const BodyEdge capy[]={
        {130,568,882},{180,534,908},{206,526,918},{228,525,914},{240,534,910},
        {254,547,898},{262,561,888},{270,579,863},{277,583,865},{299,568,878}};
    static const BodyEdge panda[]={
        {130,531,922},{174,518,938},{198,521,934},{214,529,925},{224,539,914},
        {232,550,900},{240,568,879},{245,589,858},{250,590,864},{270,571,881},{299,553,899}};
    static const BodyEdge shiba[]={
        {130,544,895},{168,531,905},{190,538,900},{206,554,883},{218,573,863},
        {230,598,840},{246,608,858},{264,596,862},{270,592,838},{299,577,851}};
    static const BodyEdge bunny[]={
        {130,537,924},{181,583,891},{208,585,891},{224,596,878},{236,592,872},
        {249,595,871},{268,601,856},{280,607,848},{299,596,859}};
    return r==CAT?cat:r==CAPYBARA?capy:r==PANDA?panda:r==SHIBA?shiba:bunny;
}

static void arm_mask(void)
{
    const BodyEdge *p=body_outline(role);
    for(int y=COLLAR_TOP;y<BOARD_Y;y++){
        ArmSpan h;
        int sy=y-arm_dy;
        if(arm_mood){
            h=face_bounds[arm_clamp(16+sy,0,FACE_ROWS-1)];
        }else{
            sy=arm_clamp(sy,130,BOARD_Y-1);
            while(sy>p[1].y)p++;
            int a=sy-p->y,b=p[1].y-p->y;
            h.lo=p->left+(p[1].left-p->left)*a/b;
            h.hi=p->right+(p[1].right-p->right)*a/b;
        }
        hidden_arm[y-COLLAR_TOP]=(ArmSpan){h.lo+arm_dx,h.hi+arm_dx};
    }
}

static Position arm_curve(int k,int ax,int ay,int bx,int by,int cx,int cy,int x,int y)
{
    int u=ARM_STEPS-k,a=u*u*u,b=3*u*u*k,c=3*u*k*k,d=k*k*k;
    return (Position){(a*ax+b*bx+c*cx+d*x+131072)>>18,(a*ay+b*by+c*cy+d*y+131072)>>18};
}

static void pet_arm(int i,int index,int grip,int dt,int front)
{
    const ArmStyle *s=arm_style+role;
    int dir=i?1:-1;
    int resting=!grip && index<0;
    int x=role_rest_x(role,i),y=REST_Y+2*sinf(now%600000*.004f+i);
    int speed=role==CAPYBARA?68:role==RABBIT?52:58;
    int pressed=0;
    int tap_lift=0;
    if(grip){
        x=mouse.x+(active(0)?18:active(1)?-18:0);
        y=mouse.y+6;speed=5;
    }else if(index>=0){
        x=keys[index].x+keys[index].w/2;
        y=keys[index].y+keys[index].h/2-16;speed=role==CAT?2:6;
        uint32_t age=now-held[index].hit;
        pressed=held[index].down && age<95;
        /* 敲击瞬间手臂中段轻微弹跳，增强连按 A/S 时的拍击节奏感。 */
        if(age<80)tap_lift=(80-(int)age)/16;
    }
    x=paws[i].x=approach(paws[i].x,x,dt,speed);
    y=paws[i].y=approach(paws[i].y,y,dt,speed);
    int lift=stage*(int)(energy*(role==CAT?3:2));
    if(resting)y-=lift;

    /* 低肩贴体动态锚点：外伸时肩袖略顺体侧外展，内跨时略贴胸下。 */
    int base_ax=i?s->right:s->left;
    int outward=(x-base_ax)*dir;
    int ax=base_ax+dir*arm_clamp(outward/28,-6,10);
    int ay=s->root+(arm_mood?4:0)+arm_clamp(outward/45,0,6);

    int target_y=y-7;
    int dx=x-ax,dy=target_y-ay;
    int stretch=(int)sqrtf((float)(dx*dx+dy*dy));
    int reaching_mouse=grip || x<BOARD_X;
    /* 以本帧桌沿处的身体轮廓定位肘心，留出半条手臂的宽度再转弯。
     * 只用肩根控制会让肘心藏在胸口后面，前臂到桌沿才突然出现。 */
    ArmSpan hem=hidden_arm[BOARD_Y-1-COLLAR_TOP];
    if(arm_mood){
        hem=chest_edge[16+BOARD_Y-1-arm_dy];
        hem.lo+=arm_dx;hem.hi+=arm_dx;
    }
    int side=i?hem.hi:hem.lo;
    int ex=side+dir*(s->mid-2);
    int cross=arm_clamp(((ex-x)*dir+36)*2,0,120);
    /* 空格这类贴近肩部的键只需探爪，不把手肘压到爪尖下方。 */
    int span=abs(ex-x);
    int near_top=arm_clamp(BOARD_Y+28-target_y,0,32);
    cross-=cross*near_top*arm_clamp(122-span,0,62)/(32*62);

    /* 贴桌自然垂弧控制点：肩部绝不向上耸起成吊钩，始终顺着体侧柔顺滑向目标键。 */
    int bx,by,cx,cy;
    if(resting){
        /* 乖巧短萌待机：微微向内收拢，像趴桌小手自然垂放。 */
        bx=ax+dir*16;
        by=ay+4-lift/2;
        cx=x+dir*8;
        cy=target_y-14-lift/2;
    }else if(reaching_mouse){
        /* 顺肩贴桌柔和斜落握鼠标。 */
        // 绕过键盘左上角，鼠标靠近键盘时也给方向键保留落爪空间。
        int gap=arm_clamp(BOARD_X-x,30,146);
        bx=x+gap-30;
        by=ay-8;
        cx=x+gap/3;
        cy=(ay+target_y)/2-8;
    }else{
        /* 同侧敲键（含 A/S/D/F/Esc/方向键）：低肩贴体自然外展，腕部轻拱落键显灵气。 */
        int ext=arm_clamp(outward,0,300);
        bx=ax+dx*34/100+dir*arm_clamp(14-ext/32,4,14);
        by=ay+arm_clamp(dy*20/100,4,22)-tap_lift;
        cx=x-dx*24/100+dir*arm_clamp(16-ext/22,2,16);
        cy=target_y-arm_clamp(22+ext/22,22,34)-tap_lift;
    }

    /* 向内敲键时从身侧绕过桌沿，保持肘部两段曲线的切向一致。 */
    /* 远端首排需要先绕出胸口再抬腕。越靠下的键，越少额外下探。 */
    int dip=arm_clamp((span-68)/6,0,36)*arm_clamp(BOARD_Y+74-target_y,0,74)/74;
    int ey=BOARD_Y+4+dip/4;
    int sag=arm_clamp(span/12,16,30);
    int dy_cross=target_y-ey;
    int c1x=ex;
    int c1y=ey+20+dip/2+arm_clamp(dy_cross*38/100,0,50);
    int c2x=(ex+x)/2+dir*arm_clamp(dy_cross/5,0,20);
    int c2y=(ey+target_y)/2+sag+dip*2/3-tap_lift;

    Position path[ARM_STEPS+1];
    uint8_t segment[ARM_STEPS+1];
    for(int k=0;k<=ARM_STEPS;k++){
        int t=k<ARM_STEPS/2?k*2:k*2-ARM_STEPS;
        Position normal=arm_curve(k,ax,ay,bx,by,cx,cy,x,target_y);
        Position bent=k<ARM_STEPS/2?
            arm_curve(t,ax,ay,ax+dir*44,ay-9,ex,ey-26,ex,ey):
            arm_curve(t,ex,ey,c1x,c1y,c2x,c2y,x,target_y);
        path[k].x=normal.x+(bent.x-normal.x)*cross/120;
        path[k].y=normal.y+(bent.y-normal.y)*cross/120;
        /* 弯肘两侧分段合并。低垂的前臂两端可能同高，中间应露出键盘。 */
        segment[k]=k<ARM_STEPS/2?0:k<ARM_STEPS*3/4?1:2;
    }

    arm_radii();
    uint16_t fur=front?s->fur:blend(s->fur,s->edge,14);
    uint16_t pad=front?s->pad:blend(s->pad,s->edge,10);
    uint16_t shade=front?s->shadow:blend(s->shadow,s->edge,16);

    /* 1. 柔和桌面接触阴影（仅非待机时投射，近键端限高不遮挡按下键高亮）。 */
    if(!resting){
        int sh_alpha=cross>20?44+cross/4:40;
        arm_layer(path,s,segment,stretch,1,3,10,ARM_STEPS,INK,sh_alpha);
        paw_cloud(s,x,y,grip,0,1,2,INK,sh_alpha);
    }

    /* 2. 统一外描边：整条胖短臂 + 云朵肉爪（无缝一体轮廓）。 */
    arm_layer(path,s,segment,stretch,0,0,0,ARM_STEPS,s->edge,256);
    paw_cloud(s,x,y,grip,pressed,0,0,s->edge,256);

    /* 3. 体积毛绒填充：下缘暗部 -> 主毛色 -> 上缘柔和顶光。 */
    arm_layer(path,s,segment,stretch,3,0,0,ARM_STEPS,shade,256);
    arm_layer(path,s,segment,stretch,5,-1,0,ARM_STEPS,fur,256);
    arm_layer(path,s,segment,stretch,8,-3,8,ARM_STEPS-4,s->glint,165);

    /* 4. 柴犬专属定长奶白毛绒袖口过渡（无论伸展多远都保持约 20px 短萌白手套）。 */
    if(s->glove){
        int g_steps=arm_clamp(ARM_STEPS*22/(stretch>24?stretch:24),4,12);
        arm_layer(path,s,segment,stretch,3,0,ARM_STEPS-g_steps,ARM_STEPS,pad,256);
    }

    /* 5. 云朵肉爪内填 + 柔光与精致趾缝（确保 (x,y) 保持准确 pad 色）。 */
    paw_cloud(s,x,y,grip,pressed,3,0,pad,256);
    paw_finish(s,x,y,grip,pressed,front);
    if(index>=0)rays(x,y+9,now-held[index].hit);
}
