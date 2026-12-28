#include "flame_logic.h"
#include "flame_masks.h"
#include "torch_designs.h"
#include <cassert>
#include <iostream>
int main() {
 using namespace fixtures;
 for(int c=0;c<=8;++c) {
  auto colour=static_cast<Colour>(c);
  const int d=flames::design(colour);
  assert(flames::appearance(false,colour)==(d<0 ? 0 : 1+2*d));
  assert(flames::appearance(true,colour)==(d<0 ? -1 : 2+2*d));
 }
 for(int k=0;k<KINDS;++k) {
  const auto kind=static_cast<Kind>(k);
  const auto w=wall_offset(kind);
  assert(flames::direction(kind)==(w.dy<0 ? 1 : w.dy>0 ? 2 : w.dx>0 ? 3 : w.dx<0 ? 4 : 0));
  const bool plain = kind==CHANDELIER || kind==IRON_CHANDELIER || kind==CAMPFIRE || kind==LANTERN;
  assert(flames::swaps_texture(kind)==!plain);
 }
 assert(!flames::swaps_texture(KINDS));
 for(int d=0;d<5;++d) for(int c=0;c<7;++c) {
  int visible=0,changed=0;
  for(int i=0;i<1024;++i) {
   visible+=bool(flames::DESIGNS[c][d][0][i]>>24);
   changed+=flames::DESIGNS[c][d][0][i]!=flames::DESIGNS[c][d][1][i];
  }
  assert(visible>80 && changed>30);
  for(int other=0;other<c;++other) {
   int silhouette=0;
   for(int i=0;i<1024;++i) silhouette+=bool(flames::DESIGNS[c][d][0][i]>>24)!=bool(flames::DESIGNS[other][d][0][i]>>24);
   assert(silhouette>20);
  }
 }

 for(int c=0;c<=8;++c) {
  auto colour=static_cast<Colour>(c);
  assert(flames::look(false,colour)==flames::OFF);
  assert(flames::look(true,colour)==((c==0 || c==4) ? -1 : c));
  auto p=flames::tint(0xf0d6fcffu,colour);
  assert((p>>24)==240);
  if(c==0 || c==4) assert(p==0xf0d6fcffu);
  else assert(p!=0xf0d6fcffu);
 }
 assert(flames::tint(0x00102030u,Colour::Amber)==0x00102030u);
 assert(flames::paint(0xf0d6fcffu,flames::OFF)==0);
 assert(flames::index(2,3,10,20)==43);
 for(auto xy : {std::pair<int,int>{-1,0},{0,-1},{10,0},{0,20}}) assert(flames::index(xy.first,xy.second,10,20)==-1);
 for(int k=0;k<KINDS;++k) {
  int n=0;for(auto m:flames::MASKS[k]) n+=m;
  for(int i=0;i<1024;++i) {
   const auto p=flames::AMBER_FLAMES[k][i];
   assert(bool(p>>24)==bool(flames::MASKS[k][i]));
   if(p>>24) assert((p&255u)>=((p>>8)&255u) && ((p>>8)&255u)>=((p>>16)&255u));
  }
  for(int i=0;i<1024;++i) {
   const std::uint32_t before=0xf0d6fcffu;
   auto after=flames::MASKS[k][i] ? flames::tint(before,Colour::Cyan) : before;
   assert((after!=before)==bool(flames::MASKS[k][i]));
  }
  assert((k==CHANDELIER || k==IRON_CHANDELIER) ? n==0 : n>30);
 }
 auto red=flames::tint(0xffffffffu,Colour::Red);assert((red&255)>((red>>8)&255)*4);
 auto white=flames::tint(0xffffffffu,Colour::White);assert((white&255)>230 && ((white>>8)&255)>230);
 std::cout<<"flame logic: all passed\n";
}
