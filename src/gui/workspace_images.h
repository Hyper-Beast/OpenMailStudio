#pragma once
namespace openmailstudio::gui {
// Host-only script. Normal link activation works even with page script and
// WebMessage disabled. The host cancels the navigation before any request.
inline constexpr char workspace_images_script[] = R"JS((url,base)=>{
  if(location.href!==url || !document.body) return;
  const ids=new Set();
  for(const img of document.images) {
    const src=img.currentSrc, prefix=base+'image/';
    if(!src.startsWith(prefix) || !img.complete || img.naturalWidth<=1 || img.naturalHeight<=1)continue;
    const id=src.slice(prefix.length);
    if(!/^[0-9]{1,2}$/.test(id) || !img.getClientRects().length ||
       getComputedStyle(img).visibility!=='visible')continue;
    const link=document.createElement('a');
    link.href=base+'view/'+id;
    link.style.cssText='display:contents!important;color:inherit!important;text-decoration:none!important';
    img.style.setProperty('cursor','zoom-in','important');
    img.before(link);
    link.append(img);
    ids.add(id);
  }
  return [...ids].join(',');
})JS";
} // namespace openmailstudio::gui
