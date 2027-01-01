// Milestone 27: save container atomicity/quota + touch/controller merge.
#include <cassert>
#include <cstdio>
#include <filesystem>
#include "input/controller_pad.h"
#include "ios/save_container.h"
using namespace bkr;
int main(){
  std::filesystem::remove_all("/tmp/bkr-save-test");
  SaveContainer saves("/tmp/bkr-save-test");
  assert(saves.dir().find("00010000/52454e45/data")!=std::string::npos);
  const uint8_t payload[]={1,2,3,4,5};
  assert(saves.Write("save.bin",payload,sizeof(payload)));
  std::vector<uint8_t> back;
  assert(saves.Read("save.bin",back) && back.size()==5 && back[4]==5);
  const uint8_t v2[]={9,9};
  assert(saves.Write("save.bin",v2,sizeof(v2)));  // atomic overwrite
  assert(saves.Read("save.bin",back) && back.size()==2 && back[0]==9);
  assert(!saves.Write("../evil",payload,1));
  assert(!saves.Write("a/b",payload,1));
  assert(!saves.Read("../evil",back));
  auto list=saves.List();
  assert(list.size()==1 && list[0].name=="save.bin" && list[0].bytes==2);
  assert(list[0].checksum==Fnv1a(v2,sizeof(v2)));
  assert(saves.TotalBytes()==2 && saves.writes()==2);
  assert(saves.Remove("save.bin") && !saves.Exists("save.bin"));
  // Touch + controller merge: buttons OR, stronger stick wins.
  MergedInputSource merged;
  TouchInput t; t.a=true; t.stick_x=0.3f; merged.SetTouch(t);
  ControllerInput c; c.connected=true; c.b=true; c.stick_x=-0.9f;
  c.right_shoulder=true; merged.SetController(c);
  PadState p=merged.Poll();
  assert(p.buttons==(kBtnA|kBtnB));
  assert(p.stick_x<-0.8f);          // controller stick stronger
  assert(p.accel_x>0.5f);           // swing pulse from shoulder
  ControllerInput off; merged.SetController(off);
  p=merged.Poll();
  assert(p.buttons==kBtnA && p.stick_x>0);  // touch only, no fake pad
  std::printf("test_milestone27 ok\n"); return 0;
}
