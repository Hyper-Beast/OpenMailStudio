export const BATCH=50, ROW=86;
const margin=5, batchOf=i=>Math.floor(i/BATCH)*BATCH;
// Blink clamps very tall elements. Map the scrollbar into a bounded CSS space;
// the viewport, selection, and all worker requests still use actual mail rows.
const maxScrollHeight=8*1024*1024;

// Scroll height represents the whole result set; only nearby headers live in memory.
export class MailWindow {
  constructor(load,search=false) {
    this.load=load;this.pages=new Map();this.total=search?0:null;this.top=0;this.height=0;
    this.selected=null;this.target=null;this.error=null;this.epoch=0;this.notify=null;
    this.through=this.applied=search?0:null;
  }
  connect(notify) {this.notify=notify;this.pump();}
  disconnect() {
    ++this.epoch;this.notify=null;this.pages.clear();this.error=null;this.target=null;
  }
  reveal(matches) {
    if(this.through!==null && matches>this.through) {this.through=matches;this.pump();}
  }
  scrollHeight() {return Math.min((this.total??0)*ROW,maxScrollHeight);}
  scrollScale(height=this.height) {
    const extent=this.scrollHeight()-height;
    return extent>0?Math.max(1,((this.total??0)*ROW-height)/extent):1;
  }
  scrollOffset(top=this.top,height=this.height) {return top/this.scrollScale(height);}
  readScroll(offset,height) {
    this.viewport(Math.min(Math.max(0,(this.total??0)*ROW-height),offset*this.scrollScale(height)),height);
  }
  range(n=this.total??0) {
    const first=Math.min(n,Math.floor(this.top/ROW));
    return [Math.max(0,first-margin),Math.min(n,Math.ceil((this.top+this.height)/ROW)+margin)];
  }
  viewport(top,height) {
    if(this.top===top && this.height===height) return;
    const [oldStart,oldEnd]=this.range();
    this.top=Math.max(0,top);this.height=height;
    const [start,end]=this.range();
    if(start!==oldStart || end!==oldEnd) {this.notify?.();this.pump();}
    else if(this.scrollScale()>1) this.notify?.(); // reposition rows between logical boundaries
  }
  row(i) {return this.pages.get(batchOf(i))?.[i%BATCH];}
  wanted(total=this.total) {
    if(total===null) return [0];
    const [start,end]=this.range(total), offsets=new Set();
    if(this.target!==null) offsets.add(batchOf(this.target));
    if(start<end) offsets.add(batchOf(Math.min(end-1,Math.floor(this.top/ROW))));
    for(let i=batchOf(start);i<end;i+=BATCH) offsets.add(i);
    // Start the adjacent batch before its rows enter the viewport.
    if(end<total && end%BATCH>BATCH-8) offsets.add(batchOf(end)+BATCH);
    return [...offsets].filter(offset=>offset<total);
  }
  choose(index) {
    if(index<0 || index>=(this.total??0)) return;
    this.target=index;this.selectLoaded();this.notify?.();this.pump();
  }
  selectLoaded() {
    const index=this.target??(this.selected===null?0:null);
    const row=index!==null && this.row(index);
    if(row) {
      // A later Ctrl-click can extend this selection after the row has been evicted.
      this.selected={index,nid:row.nid,...(row.subject?{subject:row.subject}:{}),
        ...(row.match_excerpt?{excerpt:row.match_excerpt}:{})};
      this.target=null;
    }
  }
  retry() {this.error=null;this.notify?.();this.pump();}
  async page(offset,live,through,expected,anchor=0) {
    const data=await this.load(offset,BATCH,live,through,anchor);
    if(!live()) return null;
    if(!data || data.offset!==offset || !Number.isSafeInteger(data.total) || data.total<offset ||
       (expected!==null && expected!==data.total) || (through!==null && data.total>through) ||
       data.items?.length!==Math.min(BATCH,data.total-offset)) throw Error('invalid page');
    return data;
  }
  async refreshResults(live) {
    // New hits may sort before old ones. Keep the old screen readable until all
    // visible pages of the same result snapshot are ready, then swap them together.
    const through=this.through,anchor=this.selected?.nid??0;
    const first=batchOf(Math.min(Math.floor(this.top/ROW),Math.max(0,this.total-1)));
    const data=await this.page(first,live,through,null,anchor);
    if(!data) return;
    if(data.total<this.total || (anchor && !Number.isSafeInteger(data.anchor_index))) throw Error('invalid search results');
    const pages=new Map([[first,data.items]]);
    for(const offset of this.wanted(data.total)) {
      if(pages.has(offset)) continue;
      const other=await this.page(offset,live,through,data.total);
      if(!other) return;
      pages.set(offset,other.items);
    }
    // A click or keyboard move during the read takes precedence over its old anchor.
    if (!live() || (this.selected?.nid??0)!==anchor || this.target!==null) return;
    if(anchor) this.selected={...this.selected,index:data.anchor_index};
    this.applied=through;this.total=data.total;this.pages=pages;
    this.selectLoaded();this.notify();
  }
  async pump() {
    const epoch=this.epoch,live=()=>this.notify!==null && this.epoch===epoch;
    if(!live() || this.busy===epoch || !this.load) return;
    this.busy=epoch;
    try {
      while(live()) {
        const wanted=this.wanted();
        if(this.error && !this.error.refresh && !wanted.includes(this.error.offset)) {this.error=null;this.notify();}
        const offset=wanted.find(i=>!this.pages.has(i));
        if(offset===undefined) {
          if(this.through===this.applied || this.error) break;
          try {await this.refreshResults(live);}
          catch(e) {if(live()) {this.error={refresh:true,code:e.message};this.notify();} break;}
          continue;
        }
        if(this.error?.offset===offset) break;
        try {
          const data=await this.page(offset,live,this.applied,this.total);
          if(!data) break;
          this.total=data.total;
          this.pages.set(offset,data.items);this.selectLoaded();
          const keep=new Set(this.wanted());
          // Normally at most four batches; a very tall viewport may itself need more.
          for(const old of this.pages.keys()) {
            if(this.pages.size<=Math.max(4,keep.size)) break;
            if(!keep.has(old)) this.pages.delete(old);
          }
        } catch(e) {
          if(live() && !this.wanted().includes(offset)) continue;
          if(live()) {this.error={offset,code:e.message};this.notify();}
          break;
        }
        this.notify();
      }
    } finally {if(this.busy===epoch) this.busy=null;}
  }
}
