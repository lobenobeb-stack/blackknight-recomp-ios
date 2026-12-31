// NAND save paths (milestone 2). Original, GPL-2.0-only.
// Saves live in app Documents; title id for USA Black Knight RENE8P is
// 00010000/52454e45 ("RENE"). No private data in repo.
#pragma once
#include <string>
namespace bkr {
inline std::string SaveDir(const std::string& documents){
  if(documents.empty()) return "nand/title/00010000/52454e45/data";
  return documents+"/nand/title/00010000/52454e45/data";
}
inline bool IsSafeSaveName(const std::string& n){
  if(n.empty()||n.size()>64||n=="."||n=="...") return false;
  for(char c:n) if(c=='/'||c=='\\'||c=='\0') return false;
  return n.find("..")==std::string::npos;
}
} // namespace bkr
