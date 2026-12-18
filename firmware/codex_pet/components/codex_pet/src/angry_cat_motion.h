/* 角色区横移只缓存待滑入角色。时钟、计数、键帽不进入该层。 */
enum { VIEW_X=420, VIEW_W=CW-VIEW_X, VIEW_H=BOARD_Y, DRAG_MIN=14, CHANGE_AT=92 };
static uint16_t strip[VIEW_H][VIEW_W];
static struct {
    int active,drag,dir,offset,start,end,loaded;
    unsigned to;
    uint32_t tick,duration;
} slide;
static struct {int tracking,x,y,moved,vertical;} finger;
static struct {
    int valid,changing;
    unsigned owner,shown,goal;
    uint32_t tick;
} face;
static unsigned selected_role(void)
{
    return slide.active && !slide.drag && slide.end ? slide.to : role;
}
static void settle_slide(int commit)
{
    slide.drag=0;
    slide.start=slide.offset;
    slide.end=commit?VIEW_W:0;
    slide.tick=now;
    slide.duration=commit?170+180*(VIEW_W-slide.start)/VIEW_W:155;
}
static void start_slide(unsigned to,int dir,int dragging)
{
    face.valid=0;
    slide.active=1;slide.drag=dragging;slide.dir=dir;
    slide.offset=slide.loaded=0;
    slide.to=to;
    if(!dragging)settle_slide(1);
}
static void request_role(unsigned to)
{
    if(to>=ROLE_COUNT || to==selected_role())return;
    finger.tracking=0;
    if(slide.active){
        if(to==role){settle_slide(0);return;}
        // 快速连续切换时从上一次的目标接续。
        if(selected_role()!=role)select_role(selected_role());
    }
    start_slide(to,(to+ROLE_COUNT-role)%ROLE_COUNT<=ROLE_COUNT/2?-1:1,0);
}
static void step_slide(void)
{
    if(!slide.active || slide.drag)return;
    uint32_t age=now-slide.tick;
    if(age>=slide.duration){
        if(slide.end)select_role(slide.to);
        slide.active=face.valid=0;
        return;
    }
    float u=age/(float)slide.duration;
    float ease=slide.start?u*(2-u):u*u*(3-2*u);
    slide.offset=slide.start+(int)((slide.end-slide.start)*ease);
}
static void gesture_down(int x,int y)
{
    finger.tracking=y>=0 && y<VIEW_H && x>=VIEW_X;
    finger.x=x;finger.y=y;
    finger.moved=finger.vertical=0;
}
static void gesture_move(int x,int y)
{
    if(!finger.tracking||finger.vertical)return;
    int dx=x-finger.x,dy=y-finger.y;
    if(!finger.moved){
        if(abs(dy)>DRAG_MIN && abs(dy)>abs(dx)){finger.vertical=1;return;}
        if(abs(dx)<DRAG_MIN)return;
        finger.moved=1;
        if(slide.active && !slide.drag){
            unsigned next=selected_role();
            if(next!=role)select_role(next);
            slide.active=0;
        }
    }
    int dir=dx<0?-1:1;
    if(!slide.active || (dir!=slide.dir && abs(dx)>=DRAG_MIN))
        start_slide((role+ROLE_COUNT-dir)%ROLE_COUNT,dir,1);
    slide.offset=dx*slide.dir;
    if(slide.offset<0)slide.offset=0;
    if(slide.offset>VIEW_W)slide.offset=VIEW_W;
}
static void gesture_up(int cancel)
{
    if(!finger.tracking)return;
    finger.tracking=0;
    if(slide.active&&slide.drag)settle_slide(!cancel&&slide.offset>=CHANGE_AT);
    else if(!cancel&&!finger.moved&&!finger.vertical && is_role_hit(finger.x,finger.y))
        request_role((selected_role()+1)%ROLE_COUNT);
}
static void capture_strip(void)
{
    for(int y=0;y<VIEW_H;y++)memcpy(strip[y],dst+y*CW+VIEW_X,VIEW_W*2);
}
static void composite_slide(void)
{
    int d=slide.offset;
    if(d<=0)return;
    for(int y=0;y<VIEW_H;y++){
        uint16_t *row=dst+y*CW+VIEW_X;
        if(slide.dir<0){
            memmove(row,row+d,(VIEW_W-d)*2);
            memcpy(row+VIEW_W-d,strip[y],d*2);
        }else{
            memmove(row+d,row,(VIEW_W-d)*2);
            memcpy(row,strip[y]+VIEW_W-d,d*2);
        }
        // 边缘只做短距离羽化，避免人物滑出时在时钟右侧形成硬切线。
        int feather=d<24?d:24;
        for(int x=0;x<feather;x++)row[x]=blend(base[y*CW+VIEW_X+x],row[x],x*256/feather);
    }
    if(d>150 && d<VIEW_W-150){
        int seam=VIEW_X+(slide.dir<0?VIEW_W-d:d);
        for(int j=0;j<3;j++){
            int y=74+j*46;
            box(seam-31-j*5,y,62+j*10,3,1,RGB(0xc68748),135);
            box(seam-17,y+7,37,2,1,PAPER,210);
        }
    }
}
static void actor(int nod)
{
    arm_dx=arm_dy=0;arm_mood=stage!=0;
    if(role==CAT)decorations();else if(!stage)role_effects();
    if(stage)angry_character(nod);
}
static void resting_arms(int dt)
{
    arm_mask();
    Position save[2]={paws[0],paws[1]};
    paws[0]=(Position){role_rest_x(role,0),BOARD_Y-17};paws[1]=(Position){role_rest_x(role,1),BOARD_Y-17};
    draw_arm(0,-1,0,dt,0);draw_arm(1,-1,0,dt,1);
    paws[0]=save[0];paws[1]=save[1];
}
static void prepare_slide(void)
{
    if(slide.loaded)return;
    unsigned original=role;
    uint16_t *saved=base;
    role=slide.to;
    base=(uint16_t *)(cat_data+role_offsets[role]);
    memcpy(dst,base,CW*VIEW_H*2);
    actor(0);
    resting_arms(0);
    capture_strip();
    base=saved;role=original;
    slide.loaded=1;
    if(!slide.drag)slide.tick=now;
}
/* 下沉蓄力，在最低点换表情后回弹。任一帧只使用一套眼睛和嘴。 */
static void animate_face(void)
{
    if(!face.valid || face.owner!=role || slide.active){
        face.valid=!slide.active;face.owner=role;face.shown=stage;
        face.changing=0;
        actor(0);return;
    }
    unsigned goal=stage;
    if(face.changing && now-face.tick>=260){
        face.changing=0;face.shown=face.goal;
    }
    if(!face.changing && goal!=face.shown){
        face.changing=1;face.tick=now;face.goal=goal;
    }
    if(!face.changing){actor(0);return;}
    unsigned age=now-face.tick;
    if(age<100)face.goal=goal;
    /* 平静表情烘焙在底图中。进出平静时仅让独立前景完成点头，
       其余级别仍在点头最低点切换，固定桌沿、底图与尾巴。 */
    if(!face.shown || !face.goal)stage=face.shown?face.shown:face.goal;
    else stage=age<100?face.shown:face.goal;
    float u=age<100?age*.01f:age<210?(age-100)/110.f:(age-210)*.02f;
    float t=u*u*(3-2*u);
    int dy=(int)(age<100?13*t:age<210?13-17*t:4*t-4);
    actor(dy);
    stage=goal;
}
