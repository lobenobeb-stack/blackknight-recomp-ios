// PLACEHOLDER -- no game-derived code. Real generated_dispatch.cpp is
// produced on Gabe's Windows PC from his own USA main.dol, stays private,
// and replaces this TU only in private builds. GPL-2.0-only.
#include "cpu/cpu_context.h"
#include "cpu/generated_link.h"
namespace bkr {
const DispatchTable& GeneratedDispatch(){ static const DispatchTable empty; return empty; }
const GeneratedModule& GeneratedModuleInfo(){
  static const GeneratedModule placeholder{"RENE8P", 0, 0, true, nullptr};
  return placeholder;
}
} // namespace bkr
