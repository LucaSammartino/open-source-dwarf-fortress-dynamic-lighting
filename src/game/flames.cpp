#include "flames.h"
#include "flame_logic.h"
#include "flame_masks.h"
#include "torch_designs.h"
#include "gameplay.h"
#include "map_reader.h"
#include "Core.h"
#include "modules/Maps.h"
#include "modules/DFSDL.h"
#include "modules/Textures.h"
#include "df/building_def.h"
#include "df/building_workshopst.h"
#include "df/enabler.h"
#include "df/global_objects.h"
#include "df/graphic.h"
#include "df/graphic_viewportst.h"
#include "df/world.h"
#include <SDL_surface.h>
#include <map>
#include <tuple>
namespace flames {
namespace {
// Own handles only; never retain viewport pointers or a world's raw surfaces.
// Reserved slots survive world reset. Validate their surface identity before use.
struct Tile { TexposHandle handle; int texpos; SDL_Surface *surface; };
std::map<std::tuple<std::uint64_t,int,int>,Tile> tiles;
std::map<int,int> originals;
bool ready() {
    return df::global::enabler && df::global::gps && DFHack::Maps::IsValid() &&
        !df::global::gps->do_post_init_texture_clear &&
        !df::global::gps->main_thread_requesting_reshape &&
        !DFHack::Core::getInstance().isRenderThread();
}
bool valid(int n,SDL_Surface *s) {
    const auto &raws=df::global::enabler->textures.raws;
    return n>0 && size_t(n)<raws.size() && raws[n]==s;
}
int texture(int source,fixtures::Kind kind,int look) {
    auto &raws=df::global::enabler->textures.raws;
    if (source<=0 || size_t(source)>=raws.size() || !raws[source]) return 0;
    auto *src=static_cast<SDL_Surface*>(raws[source]);
    if(src->w!=32 || src->h!=32 || src->format->BytesPerPixel!=4) return 0;
    // Content identity, not a raw index or pointer which another world can reuse.
    std::uint64_t hash=14695981039346656037ull;
    for(int y=0;y<32;++y) for(int x=0;x<128;++x) {
        hash ^= static_cast<unsigned char*>(src->pixels)[y*src->pitch+x];
        hash *= 1099511628211ull;
    }
    hash ^= src->format->format;
    auto key=std::make_tuple(hash,int(kind),look);
    auto it=tiles.find(key);
    if(it!=tiles.end()) {
        // A stale/dynamic slot is never passed to getTexposByHandle.
        if(!valid(it->second.texpos,it->second.surface)) return 0;
        originals[it->second.texpos]=source;
        return it->second.texpos;
    }
    // Bound retained reserved resources even with many different worlds/materials.
    if(tiles.size()>=512) return 0;
    auto *format_surface=DFHack::DFSDL::DFSDL_CreateRGBSurfaceWithFormat(0,1,1,32,SDL_PIXELFORMAT_RGBA32);
    if(!format_surface) return 0;
    auto *fmt=format_surface->format;
    auto *copy=DFHack::DFSDL::DFSDL_ConvertSurface(src,fmt,0);
    DFHack::DFSDL::DFSDL_FreeSurface(format_surface);
    if(!copy) return 0;
    for(int y=0;y<32;++y) for(int x=0;x<32;++x) {
        auto *p=reinterpret_cast<std::uint32_t*>(static_cast<unsigned char*>(copy->pixels)+y*copy->pitch)+x;
        if(look==0) { if(MASKS[kind][y*32+x]) *p=0; }
        else if(look==15) { if(MASKS[kind][y*32+x]) *p=AMBER_FLAMES[kind][y*32+x]; }
        else *p=DESIGNS[(look-1)/2][direction(kind)][(look-1)%2][y*32+x];
    }
    auto handle=DFHack::Textures::loadTexture(copy,true);
    if(!handle) { DFHack::DFSDL::DFSDL_FreeSurface(copy);return 0; }
    // Resolve exactly once immediately after creating our own live handle, only
    // in a loaded fortress. No overlay callback, deletion, or stale handle lookup.
    const int pos=int(DFHack::Textures::getTexposByHandle(handle));
    tiles.emplace(key,Tile{handle,pos,copy});
    if(!valid(pos,copy)) return 0;
    originals[pos]=source;
    return pos;
}
bool same_shape(int a,int b) {
    auto &raws=df::global::enabler->textures.raws;
    if(a<=0 || b<=0 || size_t(a)>=raws.size() || size_t(b)>=raws.size()) return false;
    auto *sa=static_cast<SDL_Surface*>(raws[a]), *sb=static_cast<SDL_Surface*>(raws[b]);
    if(!sa || !sb || sa->w!=32 || sa->h!=32 || sb->w!=32 || sb->h!=32 ||
       sa->format->BytesPerPixel!=4 || sb->format->BytesPerPixel!=4) return false;
    for(int y=0;y<32;++y) for(int x=0;x<32;++x) {
        auto pa=reinterpret_cast<uint32_t*>(static_cast<unsigned char*>(sa->pixels)+y*sa->pitch)[x];
        auto pb=reinterpret_cast<uint32_t*>(static_cast<unsigned char*>(sb->pixels)+y*sb->pitch)[x];
        if((pa&sa->format->Amask)!=(pb&sb->format->Amask)) return false;
    }
    return true;
}
template<class F> void viewports(F f) {
    auto *g=df::global::gps;
    if(!g) return;
    if(g->main_viewport) f(*g->main_viewport);
    for(auto *v:g->lower_viewport) if(v && v!=g->main_viewport) f(*v);
}
template<class F> void layers(df::graphic_viewportst &v,F f) {
    for(auto *p:{v.screentexpos_building_one,v.screentexpos_building_two,v.screentexpos_signpost}) if(p) f(p);
}
}
void restore() {
    if(!ready() || originals.empty()) return;
    viewports([](auto &v){layers(v,[&](int32_t *p){
        for(int i=0;i<v.dim_x*v.dim_y;++i) {
            auto it=originals.find(p[i]); if(it!=originals.end()) p[i]=it->second;
        }
    });});
}
void update() {
    if(!ready()) return;
    for(auto *b:df::global::world->buildings.other.WORKSHOP_CUSTOM) {
        if(!b || b->z>*df::global::window_z || b->z<*df::global::window_z-8) continue;
        auto kind=map_reader::fixture_kind(b);
        if(kind==fixtures::KINDS || kind==fixtures::CHANDELIER || kind==fixtures::IRON_CHANDELIER) continue;
        auto c=gameplay::controls(b->id,kind);
        const auto status=gameplay::fixture_status(*b,kind);
        if(status!=gameplay::FixtureStatus::Lit && status!=gameplay::FixtureStatus::BurnedOut) continue;
        int shown=appearance(c.on && status==gameplay::FixtureStatus::Lit,c.colour);
        // Metal construction raws have green/blue/red native flames. Amber
        // preserves their frame but must still select an amber flame.
        if(shown<0 && kind>=fixtures::COPPER_TORCH) shown=15;
        if(shown<0) continue;
        auto *d=df::building_def::find(b->custom_type);
        const int source=d->graphics_normal[1][0][1];
        int replacement=0;
        viewports([&](auto &v){
            int i=index(b->centerx-*df::global::window_x,b->centery-*df::global::window_y,v.dim_x,v.dim_y);
            if(i<0) return;
            layers(v,[&](int32_t *p){if(p[i]==source || same_shape(p[i],source)) {
                if(!replacement) replacement=texture(p[i],kind,shown);
                if(replacement) p[i]=replacement;
            }});
        });
    }
}
}
