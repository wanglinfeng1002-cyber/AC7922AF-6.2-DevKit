// 将每张透明表情图独立量化。索引 0 为透明，调色板为 RGB565。
// 20 张全彩表情直接存 RGB565 会超过 VM 边界。
struct Sample { int r,g,b,count; };
static int component(const Sample& p,int axis){return axis==0?p.r:axis==1?p.g:p.b;}
static int palette(std::vector<Sample>& samples,std::vector<Sample>& colors,int lo,int hi,int slots)
{
    int total=0,low[3]={255,255,255},high[3]={};
    for(int i=lo;i<hi;i++){
        total+=samples[i].count;
        for(int a=0;a<3;a++){
            low[a]=std::min(low[a],component(samples[i],a));
            high[a]=std::max(high[a],component(samples[i],a));
        }
    }
    if(slots<=1||hi-lo<2){
        int r=0,g=0,b=0;
        for(int i=lo;i<hi;i++){
            auto c=samples[i];r+=c.r*c.count;g+=c.g*c.count;b+=c.b*c.count;
        }
        colors.push_back({r/total,g/total,b/total,0});
        return 1;
    }
    int axis=0;
    for(int a=1;a<3;a++)if(high[a]-low[a]>high[axis]-low[axis])axis=a;
    std::sort(samples.begin()+lo,samples.begin()+hi,[axis](auto p,auto q){
        return component(p,axis)<component(q,axis);
    });
    int mid=lo,acc=0;
    do{acc+=samples[mid++].count;}while(acc*2<total && mid<hi-1);
    int used=palette(samples,colors,lo,mid,slots/2);
    return used+palette(samples,colors,mid,hi,slots-used);
}
static void write_face(std::ofstream& bin,Gdiplus::Bitmap& img,Gdiplus::Rect crop,int w,int h)
{
    Gdiplus::Bitmap tmp(w,h,PixelFormat32bppARGB);
    {
        Gdiplus::Graphics gfx(&tmp);
        gfx.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
        gfx.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
        gfx.DrawImage(&img,Gdiplus::Rect(0,0,w,h),crop.X,crop.Y,crop.Width,crop.Height,Gdiplus::UnitPixel);
    }
    Gdiplus::Rect size(0,0,w,h);
    Gdiplus::BitmapData bits;
    tmp.LockBits(&size,Gdiplus::ImageLockModeRead,PixelFormat32bppARGB,&bits);
    std::vector<int> indices(w*h,-1),hist(65536);
    for(int y=0;y<h;y++)for(int x=0;x<w;x++){
        auto p=(unsigned char*)bits.Scan0+y*bits.Stride+4*x;
        if(p[3]<120)continue;
        int id=((p[2]&248)<<8)|((p[1]&252)<<3)|(p[0]>>3);
        indices[y*w+x]=id;hist[id]++;
    }
    tmp.UnlockBits(&bits);
    std::vector<Sample> samples,colors(1);
    for(int i=0;i<65536;i++)if(hist[i])
        samples.push_back({(i>>11)*8,((i>>5)&63)*4,(i&31)*8,hist[i]});
    assert(samples.size()>1);
    palette(samples,colors,0,samples.size(),255);
    uint16_t lut[256]={};
    for(size_t j=1;j<colors.size();j++){
        const auto c=colors[j];
        lut[j]=(((c.r+4)>>3)<<11)|(((c.g+2)>>2)<<5)|((c.b+4)>>3);
    }
    for(auto c:samples){
        int closest=0,best=1000000;
        for(size_t j=1;j<colors.size();j++){
            int r=c.r-colors[j].r,g=c.g-colors[j].g,b=c.b-colors[j].b;
            int error=r*r+g*g+b*b;
            if(error<best){best=error;closest=j;}
        }
        hist[(c.r<<8)|(c.g<<3)|(c.b>>3)]=closest;
    }
    bin.write((const char*)lut,sizeof(lut));
    for(auto i:indices)bin.put(i<0?0:hist[i]);
}
static void pack_expressions(std::ofstream& bin,std::ofstream& out)
{
    const wchar_t* names[]={L"cat",L"citrus",L"panda",L"shiba",L"bunny"};
    const int widths[]={444,395,437,379,604};
    const int heights[]={303,249,301,303,301};
    out<<"static const struct { unsigned offset; int w,h; } faces[5][4]={\n";
    for(int roleIndex=0;roleIndex<5;roleIndex++){
        std::wstring file=std::wstring(L"tests/angry_cat_preview/roles/")+names[roleIndex]+L"-rage.png";
        Gdiplus::Bitmap img(file.c_str());
        if(img.GetLastStatus()!=Gdiplus::Ok)throw std::runtime_error("Missing expression sheet");
        int width=img.GetWidth(),height=img.GetHeight();
        Gdiplus::Rect size(0,0,width,height);
        Gdiplus::BitmapData bits;
        img.LockBits(&size,Gdiplus::ImageLockModeRead,PixelFormat32bppARGB,&bits);
        Gdiplus::Rect crops[4];
        for(int i=0;i<4;i++){
            int x0=width,y0=height,x1=0,y1=0;
            int left=(i%2)*width/2,top=(i/2)*height/2;
            int bottom=top+height/2;
            // 耳机兔的竖耳高于图集半高，两行的透明间隙在 455 px。
            if(roleIndex==4 && i==1)bottom=455;
            if(roleIndex==4 && i==3)top=455;
            for(int y=top;y<bottom;y++)for(int x=left;x<left+width/2;x++){
                if(*((unsigned char*)bits.Scan0+y*bits.Stride+4*x+3)<128)continue;
                x0=std::min(x0,x);y0=std::min(y0,y);x1=std::max(x1,x);y1=std::max(y1,y);
            }
            crops[i]=Gdiplus::Rect(x0,y0,x1-x0+1,y1-y0+1);
            printf("role=%d stage=%d source=%dx%d crop=%d,%d-%d,%d\n",roleIndex,i,width,height,x0,y0,x1,y1);
        }
        img.UnlockBits(&bits);
        out<<"{";
        for(int i=0;i<4;i++){
            int w=widths[roleIndex]+(i==3?12:0),h=heights[roleIndex];
            if((long long)bin.tellp()%2)bin.put(0);
            out<<"{"<<bin.tellp()<<","<<w<<","<<h<<"},";
            write_face(bin,img,crops[i],w,h);
        }
        out<<"},\n";
    }
    out<<"};\n";
}
