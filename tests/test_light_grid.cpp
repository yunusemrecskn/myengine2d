#include "RHI/TiledLights.h"
#include <cstdio>
#include <cstring>
#include <random>
#include <stdexcept>

void require(bool ok,const char* why) {if(!ok) throw std::runtime_error(why);}
std::uint32_t maskAt(const TiledLights::Block& b,glm::vec2 p) {
    if(!b.grid.z) return 0xffffffffu;
    const auto xy=glm::clamp((p-glm::vec2(b.grid))*glm::vec2(b.grid.z,b.grid.w),glm::vec2(0),glm::vec2(15));
    const auto tile=int(xy.y)*16+int(xy.x);return b.masks[tile/4][tile%4];
}
int main() {
    try {
        std::mt19937 rng(19217);std::uniform_real_distribution<float> unit(0,1);
        unsigned active=0;
        for(float scale:{1e-12f,.001f,1.f,1e8f,1e20f}) for(int scene=0;scene<20;++scene) {
            LightingUniforms lights;lights.ambient.a=1;lights.info.x=32;
            for(int i=0;i<32;++i) lights.lights[i].posRadius={scale*(i%8+unit(rng))+.25f*scale,scale*(i/8+unit(rng)),scale*(.1f+unit(rng)*.4f),1};
            auto b=TiledLights::build(lights,true);active+=b.grid.z>0;
            require(!std::memcmp(&b.base,&lights,sizeof(lights)),"public uniform prefix changed");
            require(TiledLights::build(lights,false).grid.z==0,"disable ignored");
            for(int i=0;i<32;++i) for(int sample=0;sample<80;++sample) {
                const auto l=lights.lights[i].posRadius;
                const float angle=unit(rng)*6.283185307f,r=l.z*(sample<8?1.f:unit(rng));
                const glm::vec2 p=glm::vec2(l)+glm::vec2(std::cos(angle),std::sin(angle))*r;
                require(maskAt(b,p)&(std::uint32_t(1)<<i),"contributing light omitted");
            }
        }
        require(active==100,"localized cases did not exercise grid");
        LightingUniforms all;all.ambient.a=1;all.info.x=32;
        for(auto& l:all.lights) l.posRadius={0,0,100,1};
        require(!TiledLights::build(all,true).grid.z,"fully overlapping fallback missed");
        all.lights[31].posRadius.x=std::numeric_limits<float>::quiet_NaN();
        require(!TiledLights::build(all,true).grid.z,"invalid coordinates not rejected");
        all.info.x=4;require(!TiledLights::build(all,true).grid.z,"small-list fallback missed");
        all.info.x=33;require(!TiledLights::build(all,true).grid.z,"unsupported count not rejected");
        std::puts("PASS light grid: 256000 conservative samples / bit31 / scales / prefix / disabled / dense / invalid fallback");
        return 0;
    } catch(const std::exception& e) {std::fprintf(stderr,"FAIL %s\n",e.what());return 1;}
}
