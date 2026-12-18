// Build paired and solo AQSC v2 assets from original lotus contours and existing water and banks.
// Build: c++ -O2 -std=c++17 pack_jade.cpp $(pkg-config --cflags --libs libpng) -o pack_jade
// Run from this directory. Preview PNGs and scene12{,r,s}.bin go to the output directory.
#include <png.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>
using namespace std;
using Bytes=vector<uint8_t>;
namespace fs=std::filesystem;
constexpr int W=1280,H=452,GAP=60,PAN=2*W+GAP;
struct RGBA { uint8_t r,g,b,a; };
struct Texture {
    int w,h;
    vector<RGBA> data;
    Texture(int width=PAN,int height=H):w(width),h(height),data(w*h){}
    RGBA &at(int x,int y){return data[y*w+x];}
    void load(const char *path){
        png_image img{};
        img.version=PNG_IMAGE_VERSION;
        if(!png_image_begin_read_from_file(&img,path)) throw runtime_error(img.message);
        if(img.width!=unsigned(w)||img.height!=unsigned(h)) throw runtime_error(path);
        img.format=PNG_FORMAT_RGBA;
        if(!png_image_finish_read(&img,nullptr,data.data(),0,nullptr)) throw runtime_error(img.message);
        png_image_free(&img);
    }
    void save(const fs::path &path) const {
        png_image img{};
        img.version=PNG_IMAGE_VERSION;
        img.width=w; img.height=h; img.format=PNG_FORMAT_RGBA;
        if(!png_image_write_to_file(&img,path.c_str(),0,data.data(),0,nullptr)) throw runtime_error(img.message);
    }
};
static uint8_t to_u8(double v){return uint8_t(clamp(lround(v),0L,255L));}
static RGBA over(RGBA top,RGBA base){
    const int a=top.a*255,b=(255-top.a)*base.a;
    if(!a) return base;
    auto mix=[&](int t,int u){return to_u8(double(a*t+b*u)/(a+b));};
    return {mix(top.r,base.r),mix(top.g,base.g),mix(top.b,base.b),to_u8((a+b)/255.)};
}
struct Rect { int x,y,w,h; };
// Area sample in premultiplied alpha. A plant and its stem are one sprite on one plane.
static void sprite(Texture &dst, Texture &src,Rect uv,Rect dstRect){
    const auto [left,top,w,h]=dstRect;
    for(int y=max(0,top);y<min(H,top+h);y++) for(int x=max(0,left);x<min(PAN,left+w);x++){
        double a=0,r=0,g=0,b=0;
        for(int j=0;j<4;j++) for(int i=0;i<4;i++){
            const int dx=int((x-left+(i+.5)/4)*uv.w/w);
            const int dy=int((y-top+(j+.5)/4)*uv.h/h);
            auto p=src.at(uv.x+dx,uv.y+dy);
            a+=p.a; r+=p.r*p.a; g+=p.g*p.a; b+=p.b*p.a;
        }
        if(a<16*8) continue;
        auto opacity=to_u8((a/16-8)*255/239.);
        auto &out=dst.at(x,y);
        out=over({to_u8(r/a),to_u8(g/a),to_u8(b/a),opacity},out);
    }
}
// Contours in original 2620x452 coordinates. Supersample only the depth edges.
// Draw complete plants back to front so a vein or highlight never cuts a hole.
struct Point { double x,y; };
static void polygon(Texture &layer, initializer_list<Point> outline) {
    vector<Point> p(outline);
    auto bounds=minmax_element(p.begin(),p.end(),[](Point a,Point b){return a.y<b.y;});
    vector<double> xs;
    for(int y=max(0,int(bounds.first->y));y<min(H,int(ceil(bounds.second->y)));++y){
        array<int,PAN> coverage{};
        for(int k=0;k<4;k++){
            double v=y+(k+.5)/4;
            xs.clear();
            auto prev=p.back();
            for(auto q:p){
                if((prev.y>v)!=(q.y>v))
                    xs.push_back(prev.x+(v-prev.y)*(q.x-prev.x)/(q.y-prev.y));
                prev=q;
            }
            sort(xs.begin(),xs.end());
            for(size_t i=1;i<xs.size();i+=2){
                int l=max(0,int(round(xs[i-1]*4))), r=min(PAN*4,int(round(xs[i]*4)));
                for(int x=l;x<r;x++) ++coverage[x/4];
            }
        }
        for(int x=0;x<PAN;x++) {
            auto &a=layer.at(x,y).a;
            a=max(a,to_u8(coverage[x]*255./16));
        }
    }
}
static void contours(Texture &mid,Texture &front,Texture &scene){
    // Far canopy and the two narrow stems behind the large left pad.
    polygon(mid,{{0,73},{48,70},{119,80},{103,66},{100,54},{90,38},{70,24},{33,0},{698,0},{705,12},{706,27},{700,39},{691,50},{676,60},
        {656,71},{630,79},{595,88},{557,94},{520,96},{492,94},{488,103},
        {477,110},{464,116},{440,126},{405,129},{380,129},{386,140},{380,149},
        {365,154},{331,158},{295,162},{257,165},{243,165},{257,175},{254,180},
        {234,185},{200,187},{167,184},{134,181},{112,176},{89,167},{63,169},
        {29,166},{0,159}});
    polygon(mid,{{60,134},{72,139},{51,170},{42,181},{35,197},{31,214},{33,230},
        {39,244},{43,255},{28,255},{25,247},{20,228},{18,213},{20,199},
        {26,184},{35,169}});
    polygon(mid,{{214,146},{225,152},{198,181},{177,202},{166,218},{163,231},
        {166,244},{173,259},{178,266},{167,266},{161,262},{153,245},{151,228},
        {154,215},{162,201},{177,182}});
    // Second sunlit pad's stem. Keep the dark side and the bright rim together.
    polygon(mid,{{350,109},{371,109},{360,132},{345,150},{325,164},{303,181},
        {290,197},{282,215},{280,229},{283,244},{292,259},{311,281},{325,300},
        {337,320},{340,330},{325,330},{321,326},{306,302},{284,275},{272,257},
        {265,239},{264,223},{269,205},{279,188},{296,170},{319,152},{336,135}});
    // Main leaf, underside and stem.
    polygon(front,{{33,0},{446,0},{465,10},{477,22},{481,37},{477,46},
        {455,54},{427,57},{401,54},{371,55},{345,61},{322,68},{307,76},
        {291,81},{271,85},{254,85},{235,81},{218,68},{188,60},{161,54},
        {131,44},{100,37},{77,29},{57,12}});
    polygon(front,{{218,50},{251,51},{232,76},{212,96},{189,116},{166,138},
        {147,160},{136,180},{130,200},{128,218},{131,237},{140,260},
        {151,277},{173,304},{199,331},{218,356},{234,389},{205,394},
        {192,366},{170,338},{143,308},{124,282},{111,257},{102,235},
        {100,217},{102,197},{109,178},{119,158},{135,139},{155,118},
        {185,92},{203,74}});
    // The little floating pad and its roots remain at the far right.
    polygon(mid,{{2424,37},{2432,29},{2453,23},{2484,17},{2527,15},{2560,17},
        {2584,21},{2601,29},{2602,34},{2591,40},{2563,46},{2526,51},
        {2490,52},{2456,48},{2435,44}});
    // Fine roots: stay within the silhouettes. Do not select the light shaft.
    for(int y=49;y<123;y++)for(int x=2467;x<2563;x++){
        auto c=scene.at(x,y);
        auto &a=mid.at(x,y).a;
        a=max(a,to_u8(min((int(c.g)-c.b-13)*5.,(c.r-.54*c.b)*5.)));
    }
    // The fine left root sits on a bright shaft of light. Evaluate local
    // contrast against its neighbours so the shaft itself stays transparent.
    for(int y=95;y<211;y++)for(int x=463;x<524;x++){
        if(x<498-(y-95)*.45)continue;
        int r=scene.at(x,y).r;
        int contrast=r-(scene.at(x-3,y).r+scene.at(x+3,y).r)/2;
        auto &a=mid.at(x,y).a;
        a=max(a,to_u8((contrast-7)*4.));
    }
}
static void put(Bytes &v,int n,int count=2){
    for(int i=0;i<count;i++)v.push_back((n>>(8*i))&255);
}
static void pack(const fs::path &path,int side,Texture &water,Texture &mid,Texture &front,Texture &scene){
    Bytes pixels,offsets,runs;
    int count[5]={};
    const int dither[]={0,8,2,10,12,4,14,6,3,11,1,9,15,7,13,5};
    for(int y=0;y<H;y++){
        array<int,W> cmd{},alpha{};
        for(int x=0;x<W;x++){
            int u=x+side*(W+GAP);
            RGBA f=front.at(u,y),m=mid.at(u,y),p=scene.at(u,y);
            if(water.at(u,y).a!=255)throw runtime_error("Incomplete water plate");
            int d=dither[(y%4)*4+u%4];
            auto q=[&](int c,int n){return (c*n*16+d*255)/(255*16);};
            put(pixels,(q(p.r,31)<<11)|(q(p.g,63)<<5)|q(p.b,31));
            // An opaque near object always wins. Only fringe pixels need alpha payloads.
            bool near=f.a>=16;
            int cov=near?f.a:m.a;
            alpha[x]=(cov*32+127)/255;
            if(alpha[x]>=2)cmd[x]=(near?1:3)+(alpha[x]<32);
            count[cmd[x]]++;
        }
        put(offsets,int(runs.size()),4);
        for(int x=0;x<W;){
            int start=x,op=cmd[x++];
            while(x<W&&cmd[x]==op)++x;
            if(!op)continue;
            runs.push_back(op); put(runs,start); put(runs,x-start);
            if(op==2||op==4)for(int i=start;i<x;i++)runs.push_back(alpha[i]);
        }
        runs.push_back(0);
    }
    const int size=int(offsets.size()+runs.size());
    if(size>262144||!count[1]||!count[3])throw runtime_error("Invalid depth stream");
    Bytes header={'A','Q','S','C'};
    put(header,W);put(header,H);
    header.insert(header.end(),{1,2,38,0}); put(header,size,4);
    for(int n:{side?827:376,side?323:354,side?52:57,side?21:34,side?705:530,side?240:260}) put(header,n);
    header.insert(header.end(),{4,84,30,2});
    ofstream file(path,ios::binary);
    file.exceptions(ios::failbit|ios::badbit);
    for(auto v:{&header,&pixels,&offsets,&runs})file.write((const char*)v->data(),v->size());
    file.close();
    printf("%s RLE=%d near=%d mid=%d soft=%d\n",path.c_str(),size,count[1],count[3],count[2]+count[4]);
}
static void pack_solo(const fs::path &dir,Texture &bg,Texture &leaves,Texture &pads,Texture &banks){
    Texture water,mid,front,scene;
    sprite(water,bg,{860,0,W,H},{0,0,W,H});
    sprite(mid,leaves,{0,0,760,H},{-89,-5,760,H});
    sprite(front,pads,{0,0,760,H},{-89,-5,760,H});
    sprite(mid,leaves,{2400,0,220,155},{1062,8,202,142});
    sprite(front,banks,{0,150,1536,315},{-82,257,1030,211});
    sprite(front,banks,{0,508,1536,420},{563,238,770,235});
    for(int i=0;i<PAN*H;i++)scene.data[i]=over(front.data[i],over(mid.data[i],water.data[i]));
    pack(dir/"scene12s.bin",0,water,mid,front,scene);
}
int main(int argc,char **argv){
    if(argc!=2)throw runtime_error("pack_jade OUTPUT_DIRECTORY");
    fs::path dir=argv[1];fs::create_directories(dir);
    Texture env(2170,725),banks(1536,1024),original;
    env.load("art/water.png");banks.load("art/banks.png");original.load("art/original.png");
    Texture water,mid,front,scene,shore;
    sprite(water,env,{0,178,2170,368},{0,0,PAN,H});
    contours(mid,front,original);
    for(int i=0;i<PAN*H;i++){
        auto p=original.data[i];
        auto &m=mid.data[i],&f=front.data[i];
        if(f.a==255)m.a=0;
        if(m.a)m={p.r,p.g,p.b,m.a};
        if(f.a)f={p.r,p.g,p.b,f.a};
    }
    // The original bank hid these stems higher up. Continue just their ends
    // behind the current rocks, sampling the texture of the same stem.
    auto stem=[&](int top, int base, int x0, int x1, int end, int curve){
        for(int y=top;y<base;y++){
            double t=double(y-top)/(base-top);
            double left=x0+(end-x0)*t+curve*t*(1-t);
            int row=top-1-int(t*10);
            for(int x=int(left);x<=int(left)+x1-x0+1;x++){
                double u=clamp(x+1.-left,0.,1.)*clamp(left+x1-x0-x,0.,1.);
                if(!u)continue;
                int sample=x0+int((x-left+0.5)*.91)-int((top-row)*(x0>300?.38:.54));
                auto c=original.at(sample,row);
                double shade=1-.44*t;
                mid.at(x,y)={to_u8(c.r*shade),to_u8(c.g*shade),to_u8(c.b*shade),to_u8(255*u)};
            }
        }
    };
    stem(255,330,28,43,63,4);
    stem(266,354,167,178,214,18);
    stem(330,397,325,340,343,16);
    mid.save(dir/"lotus-mid.png");front.save(dir/"lotus-front.png");
    pack_solo(dir,water,mid,front,banks);
    sprite(shore,banks,{0,150,1536,315},{-47,247,1195,241});
    sprite(shore,banks,{0,508,1536,420},{1610,183,1050,316});
    shore.save(dir/"banks.png");
    for(int i=0;i<PAN*H;i++)front.data[i]=over(shore.data[i],front.data[i]);
    for(int i=0;i<PAN*H;i++)scene.data[i]=over(front.data[i],over(mid.data[i],water.data[i]));
    water.save(dir/"water.png");mid.save(dir/"mid.png");front.save(dir/"front.png");
    scene.save(dir/"panorama.png");
    pack(dir/"scene12.bin",0,water,mid,front,scene);
    pack(dir/"scene12r.bin",1,water,mid,front,scene);
    return 0;
}
