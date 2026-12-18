// Rebuild paired AQSC v2 occlusion runs and compose the independent solo views.
// Inputs: aq_scene13.bin through aq_scene18r.bin, or the TF names without aq_.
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
namespace fs=std::filesystem;
using Bytes=vector<uint8_t>;
constexpr int W=1280,H=452,GAP=60,PAN=W*2+GAP, HEADER=32, DATA=HEADER+2*W*H;
struct RGB { int r,g,b; };
struct Point { double x,y; };
struct Layout {
    int cropLeft,cropRight;
    double scaleLeft,scaleRight;
    int joinTop,joinBottom,feather;
};
struct Mask {
    Bytes a=Bytes(PAN*H);
    // Four subpixel scanlines and exact horizontal coverage, rounded to AQSC's 32 steps.
    void poly(initializer_list<Point> outline, bool hole=false){
        auto b=minmax_element(outline.begin(),outline.end(),[](Point p,Point q){return p.y<q.y;});
        vector<double> xs;
        for(int y=max(0,int(b.first->y));y<min(H,int(ceil(b.second->y)));y++){
            array<double,PAN> coverage{};
            for(int k=0;k<4;k++){
                double v=y+(k+.5)/4;
                xs.clear();
                auto prev=*(outline.end()-1);
                for(auto q:outline){
                    if((prev.y>v)!=(q.y>v))
                        xs.push_back(prev.x+(v-prev.y)*(q.x-prev.x)/(q.y-prev.y));
                    prev=q;
                }
                sort(xs.begin(),xs.end());
                for(size_t i=1;i<xs.size();i+=2){
                    for(int x=max(0,int(xs[i-1]));x<min(double(PAN),xs[i]);x++)
                        coverage[x]+=min(x+1.,xs[i])-max(double(x),xs[i-1]);
                }
            }
            for(int x=0;x<PAN;x++)if(coverage[x]>0){
                auto &d=a[y*PAN+x];
                int value=lround(8*coverage[x]);
                d=hole?min(int(d),32-value):max(int(d),value);
            }
        }
    }
    // Keep the water visible through rings regardless of highlights on the rim.
    void hole(double x,double y,double w,double h){
        for(int j=int(y-h-1);j<=y+h+1;j++)for(int i=int(x-w-1);i<=x+w+1;i++){
            auto &v=a.at(j*PAN+i);
            double d=hypot((i+.5-x)/w,(j+.5-y)/h);
            v=min<int>(v,clamp(lround(32*(.5+(d-1)*h)),0L,32L));
        }
    }
};
struct Scene {
    vector<RGB> color=vector<RGB>(PAN*H);
    array<Bytes,2> plate;
    Mask mid,front;
    // Local mattes for strands only. A whole connected object stays at one depth.
    template<class Score>
    void detail(Mask &m,int l,int t,int r,int b,Score score){
        for(int y=t;y<b;y++)for(int x=l;x<r;x++){
            int i=y*PAN+x;
            int v=clamp<int>(lround(score(color[i],x,y)),0,32);
            if(v>1)m.a[i]=max<int>(v,m.a[i]);
        }
    }
    void wreck();
    void forest();
    void ruins();
    void reef();
    void ice();
    void glow();
    void read(const fs::path &p,int side){
        ifstream f(p,ios::binary);
        Bytes &s=plate[side];
        s.resize(DATA);
        if(!f.read((char*)s.data(),DATA)||string(s.begin(),s.begin()+4)!="AQSC"||
           s[4]+256*s[5]!=W||s[6]+256*s[7]!=H||s[8]!=1||s[9]!=2||s[10]!=38||s[28]!=4)
            throw runtime_error("Unexpected scene: "+p.string());
        for(int y=0;y<H;y++)for(int x=0;x<W;x++){
            int j=HEADER+2*(y*W+x), c=s[j]+256*s[j+1];
            color[y*PAN+x+side*(W+GAP)]={(c>>11)*255/31,(c>>5&63)*255/63,(c&31)*255/31};
        }
    }
    void write(const fs::path &p,int side){
        Bytes out=plate[side];
        out.resize(DATA+4*H);
        auto put32=[&](int at,int v){for(int k=0;k<4;k++)out[at+k]=v>>(8*k);};
        auto put16=[&](int v){out.push_back(v&255);out.push_back(v>>8);};
        int count[5]={};
        for(int y=0;y<H;y++){
            array<int,W> op{},alpha{};
            for(int x=0;x<W;x++){
                int i=y*PAN+x+side*(W+GAP);
                bool near=front.a[i]>=2;
                int v=near?front.a[i]:mid.a[i];
                alpha[x]=v;
                if(v>=2)op[x]=(near?1:3)+(v<32);
                count[op[x]]++;
            }
            // One run header costs five bytes. Fold tiny solid spans into the
            // adjacent soft edge of the same layer, retaining full opacity.
            for(int x=0;x<W;){
                int start=x,code=op[x++];
                while(x<W&&op[x]==code)++x;
                if(!(code&1))continue;
                int adjacent=(start>0 && op[start-1]==code+1)+(x<W && op[x]==code+1);
                if(x-start<5*adjacent)fill(op.begin()+start,op.begin()+x,code+1);
            }
            put32(DATA+y*4,int(out.size())-DATA-4*H);
            for(int x=0;x<W;){
                int start=x,code=op[x++];
                while(x<W&&op[x]==code)++x;
                if(!code)continue;
                out.push_back(code);put16(start);put16(x-start);
                if(!(code&1))for(int k=start;k<x;k++)out.push_back(alpha[k]);
            }
            out.push_back(0);
        }
        int n=int(out.size())-DATA;
        if(n>262144||!count[1]||!count[3])throw runtime_error("Bad depth stream: "+p.string());
        put32(12,n);
        ofstream file(p,ios::binary);
        file.exceptions(ios::failbit|ios::badbit);
        file.write((char*)out.data(),out.size());file.close();
        printf("%s %d bytes, near %d, mid %d, edges %d\n",p.filename().c_str(),n,count[1],count[3],count[2]+count[4]);
    }
    void solo(const fs::path &path,Layout v) const {
        Scene dst;
        dst.plate[0]=plate[0];
        // The fish entry point, radius and exit belong to the left bank.
        auto &header=dst.plate[0];
        for(int offset:{16,20,24}){
            int u=header[offset]+256*header[offset+1];
            int mapped=lround((u-(offset==20?0:v.cropLeft))*v.scaleLeft);
            header[offset]=mapped&255;
            header[offset+1]=mapped>>8;
        }
        // Use identical texture coordinates and weights for RGB and both masks.
        // The diagonal join passes between the two banks, away from silhouettes.
        for(int y=0;y<H;y++){
            double join=v.joinTop+(v.joinBottom-v.joinTop)*y/double(H-1);
            // Keep the overlap narrow along the textured sand and rock line.
            double feather=v.feather*(1-.74*clamp((y-275)/95.,0.,1.));
            for(int x=0;x<W;x++){
                double t=clamp(.5+(x+.5-join)/(2*feather),0.,1.);
                t=t*t*(3-2*t);
                double r=0,g=0,b=0,m=0,n=0;
                auto sample=[&](double u,double weight){
                    if(weight<=0)return;
                    int x0=int(floor(u));
                    if(x0<0||x0+1>=PAN||(x0<W+GAP && x0+1>=W))
                        throw runtime_error("Solo sample outside painted wings");
                    for(int dx=0;dx<=1;dx++){
                        int i=y*PAN+x0+dx;
                        double w=weight*(dx?u-x0:1-(u-x0));
                        r+=color[i].r*w;g+=color[i].g*w;b+=color[i].b*w;
                        n+=front.a[i]*w;
                        if(front.a[i]<2)m+=mid.a[i]*w;
                    }
                };
                sample(v.cropLeft+(x+.5)/v.scaleLeft-.5,1-t);
                sample(PAN-v.cropRight-(W-x-.5)/v.scaleRight-.5,t);
                int i=y*PAN+x;
                dst.front.a[i]=lround(n);
                dst.mid.a[i]=lround(m);
                int c=(lround(r*31/255)<<11)|(lround(g*63/255)<<5)|lround(b*31/255);
                int j=HEADER+2*(y*W+x);
                dst.plate[0][j]=c&255;
                dst.plate[0][j+1]=c>>8;
            }
        }
        dst.write(path,0);
    }
    void preview(const fs::path &base){
        // The 60 px bezel is intentionally transparent. No reconstruction of hidden scenery.
        for(int layer=0;layer<3;layer++){
            Bytes out(PAN*H*4);
            for(int i=0;i<PAN*H;i++){
                int n=front.a[i],m=n>=2?0:mid.a[i];
                auto c=color[i];
                int alpha=layer==2?n:layer==1?m:32;
                if(!layer)c=n>=2?RGB{245,170,54}:m>=2?RGB{22,191,199}:RGB{10,25,32};
                if(layer&&alpha<2)continue;
                out[4*i]=c.r;out[4*i+1]=c.g;out[4*i+2]=c.b;out[4*i+3]=(alpha*255+16)/32;
            }
            png_image png{};png.version=PNG_IMAGE_VERSION;png.width=PAN;png.height=H;png.format=PNG_FORMAT_RGBA;
            auto name=base.string()+(layer==0?"-depth.png":layer==1?"-mid.png":"-front.png");
            if(!png_image_write_to_file(&png,name.c_str(),0,out.data(),0,nullptr))throw runtime_error(png.message);
        }
    }
};
#include "contours.h"
int main(int argc,char**argv){
    if(argc!=3)throw runtime_error("pack_depth INPUT_ASSETS EMPTY_OUTPUT_DIR");
    const fs::path src=argv[1],dst=argv[2];
    fs::create_directories(dst);
    if(fs::equivalent(src,dst))throw runtime_error("Choose a separate output directory");
    void(Scene::*draw[])()={&Scene::wreck,&Scene::forest,&Scene::ruins,&Scene::reef,&Scene::ice,&Scene::glow};
    const char* names[]={"02-wreck","03-forest","04-ruins","05-reef","06-ice","07-glow"};
    const Layout layouts[]={
        {72,24,.97,.98,690,640,100}, // wreck and anchor
        {14,42,.91,.94,896,490,92},  // upper kelp trails farther than its roots
        {10,20,.92,.87,640,568,78},  // column and steps
        {36,28,.88,.93,602,672,76},  // reef arch and fan
        {45,22,.94,.89,895,389,96},  // ice shelf above, rocks below
        { 8,10,.98,.98,690,657,94}   // sponges and tree
    };
    const string prefix=fs::exists(src/"aq_scene13.bin")?"aq_":"";
    for(int k=0;k<6;k++){
        Scene s;
        auto filename=[&](int side){return "scene"+to_string(k+13)+(side?"r.bin":".bin");};
        for(int side:{0,1})s.read(src/(prefix+filename(side)),side);
        (s.*draw[k])();
        for(int side:{0,1})s.write(dst/filename(side),side);
        s.solo(dst/("scene"+to_string(k+13)+"s.bin"),layouts[k]);
        s.preview(dst/names[k]);
    }
}
