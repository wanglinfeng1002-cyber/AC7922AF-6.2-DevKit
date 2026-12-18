// c++ -O2 -std=c++17 pack.cpp $(pkg-config --cflags --libs libpng) -o pack
// ./pack swim.png ../../firmware/codex_pet/aquarium/assets/aq_mermaid.bin
// ./pack dance.png ../../firmware/codex_pet/aquarium/assets/aq_dance.bin dance
#include <png.h>
#include <string>
#include <algorithm>
#include <cmath>
#include <fstream>
#include <vector>

// Encode swimming as AQS2 and ballet as trimmed AQMB rows (RGB565 + alpha 0..32).
// Integrate coverage in premultiplied space to preserve the translucent fins.
int main(int argc, char **argv)
{
    const bool dance=argc==4 && std::string(argv[3])=="dance";
    if(argc!=3 && !dance) return 1;
    png_image im{};
    im.version=PNG_IMAGE_VERSION;
    if(!png_image_begin_read_from_file(&im,argv[1])) return 2;
    if(im.width!=1254 || im.height!=1254) return 3;
    im.format=PNG_FORMAT_RGBA;
    std::vector<unsigned char> rgba(PNG_IMAGE_SIZE(im));
    if(!png_image_finish_read(&im,nullptr,rgba.data(),0,nullptr)) return 4;
    std::ofstream out(argv[2],std::ios::binary);
    out.write(dance ? "AQMB" : "AQS2",4);
    int w=dance ? 144 : 216, h=dance ? 192 : 144;
    int cols=dance ? 4 : 2;
    double scale=418.0/h;
    std::vector<unsigned char> row(w*3);
    for(int pose=0;pose<cols*3;pose++) {
        if(!dance) out.put(char(w&255)).put(char(w>>8)).put(char(h)).put(char(153)).put(72).put(70);
        double base=1254.0/cols*(pose%cols);
        for(int y=0;y<h;y++) {
          for(int x=0;x<w;x++) {
            double x0=base+x*scale, y0=y*scale, x1=base+(x+1)*scale, y1=(y+1)*scale;
            double a=0, c[3]={};
            for(int v=int(y0);v<y1 && v<418;v++) for(int u=int(x0);u<x1 && u<1254;u++) {
                const auto *p=&rgba[((v+418*(pose/cols))*im.width+u)*4];
                double weight=(std::min(u+1.,x1)-std::max(x0,double(u)))*
                              (std::min(v+1.,y1)-std::max(y0,double(v)))*p[3];
                a+=weight;
                for(int k=0;k<3;k++) c[k]+=p[k]*weight;
            }
            int alpha=std::lround(32*a/(255*scale*scale));
            int rgb=alpha ? (int(c[0]/a+.5)>>3)<<11 | (int(c[1]/a+.5)>>2)<<5 | (int(c[2]/a+.5)>>3) : 0;
            row[3*x]=rgb&255;
            row[3*x+1]=rgb>>8;
            row[3*x+2]=alpha;
          }
          int first=0,end=w;
          if(dance) {
              while(first<end && !row[first*3+2]) ++first;
              while(end>first && !row[(end-1)*3+2]) --end;
              out.put(char(first)).put(char(end-first));
          }
          out.write(reinterpret_cast<const char *>(row.data()+first*3),3*(end-first));
        }
    }
    out.close();
    return out ? 0 : 5;
}
