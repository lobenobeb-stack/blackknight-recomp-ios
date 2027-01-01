// Milestone 7: Gabe's WiiNative gx_fifo + disc_fs integrated verbatim.
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include "wiinative/gx_fifo.h"
#include "wiinative/disc_fs.h"
int main() {
  // GX FIFO seam: viewport/scissor decode (documented examples), NOP
  // stream, truncated command stops with completed-prefix contract.
  float raw[6] = {320,-240,0,662,582,0}, x,y,w,h;
  gx_decode_viewport(raw,&x,&y,&w,&h);
  assert(x==0 && y==0 && w==640 && h==480);
  int x0,y0,x1,y1,ox,oy;
  gx_decode_scissor((342u<<12)|342u,(981u<<12)|821u,0x02ACAB,&x0,&y0,&x1,&y1,&ox,&oy);
  assert(x0==0 && y0==0 && x1==639 && y1==479);
  gx_fifo_state st; gx_fifo_state_init(&st);
  uint8_t nops[4] = {0,0,0,0}; gx_vertex verts[3];
  auto r = gx_fifo_process(&st,nops,4,verts,3);
  assert(r.status==GX_FIFO_OK && r.offset==4 && r.draws==0);
  uint8_t trunc[2] = {0x90,0x00}; // triangle cmd, count incomplete
  r = gx_fifo_process(&st,trunc,2,verts,3);
  assert(r.status==GX_FIFO_TRUNCATED);
  assert(gx_fifo_ack_xfb_presentation(&st)==0);
  gx_fifo_state_free(&st);
  // disc_fs seam (DI/FS backing): synthetic tree only, no game data.
  char tmpl[] = "/tmp/bkr_m7_XXXXXX"; char* root = mkdtemp(tmpl); assert(root);
  std::string sub = std::string(root)+"/sound"; assert(mkdir(sub.c_str(),0755)==0);
  std::string f = sub+"/test.bin";
  FILE* fp=fopen(f.c_str(),"wb"); assert(fp);
  const char data[]="BKR7DATA"; assert(fwrite(data,1,8,fp)==8); fclose(fp);
  wn_disc_fs fs; assert(wn_disc_fs_init(&fs,root)==WN_DISC_OK);
  char out[WN_DISC_FS_MAX_PATH];
  assert(wn_disc_fs_resolve(&fs,"../escape",out,sizeof out)==WN_DISC_BAD_PATH);
  int handle=-1; assert(wn_disc_fs_open(&fs,"/sound/test.bin",&handle)==WN_DISC_OK);
  uint64_t size=0; assert(wn_disc_fs_size(&fs,handle,&size)==WN_DISC_OK && size==8);
  char buf[9]={}; size_t got=0;
  assert(wn_disc_fs_read(&fs,handle,buf,8,&got)==WN_DISC_OK && got==8);
  assert(memcmp(buf,data,8)==0); assert(wn_disc_fs_close(&fs,handle)==WN_DISC_OK);
  assert(wn_disc_fs_count_files(root)==1);
  // Wii DVD lookup is case-insensitive; host tree keeps disc
  // case. Guest asking another case must still open the file
  // (iOS/Linux filesystems may not fold case for us).
  int h2=-1; assert(wn_disc_fs_open(&fs,"/SOUND/TEST.BIN",&h2)==WN_DISC_OK);
  assert(wn_disc_fs_close(&fs,h2)==WN_DISC_OK);
  int h3=-1; assert(wn_disc_fs_open(&fs,"/sound/nope.bin",&h3)==WN_DISC_NOT_FOUND);
  // FST mastering order: case-insensitive uppercase compare,
  // so a.bin sorts before _.bin (plain strcmp reverses them).
  for (const char* n : {"a.bin", "_.bin"}) {
    std::string fp2 = std::string(root)+"/"+n;
    FILE* f2=fopen(fp2.c_str(),"wb"); assert(f2);
    assert(fwrite(data,1,8,f2)==8); fclose(f2);
  }
  assert(wn_disc_fs_build_fst(&fs)==WN_DISC_OK);
  size_t fst_size=0; uint32_t entries=0;
  assert(wn_disc_fs_fst(&fs,&fst_size,&entries) && fst_size>0 && entries>=2);
  char vbuf[8]={};
  assert(wn_disc_fs_read_at_offset(&fs,WN_DISC_FST_FIRST_OFFSET,vbuf,8)==WN_DISC_OK);
  assert(memcmp(vbuf,data,8)==0);
  assert(wn_disc_fs_read_at_offset(&fs,0x7fffffff,vbuf,8)==WN_DISC_NOT_FOUND);
  const uint8_t* fst = wn_disc_fs_fst(&fs,&fst_size,&entries);
  // String table is NUL-separated names; search bounded.
  auto find_name = [&](const char* name) -> const char* {
    size_t nl = strlen(name);
    for (size_t i = entries*12; i + nl < fst_size; i++)
      if (memcmp(fst + i, name, nl) == 0 && fst[i+nl] == 0)
        return (const char*)fst + i;
    return nullptr;
  };
  const char* pa = find_name("a.bin");
  const char* pu = find_name("_.bin");
  assert(pa && pu && pa < pu);
  wn_disc_fs_free(&fs);
  remove(f.c_str());
  remove((std::string(root)+"/a.bin").c_str());
  remove((std::string(root)+"/_.bin").c_str());
  rmdir(sub.c_str()); rmdir(root);
  puts("milestone7 ok"); return 0;
}
