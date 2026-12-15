#!/usr/bin/env python3
"""Write a fast keyboard review page.  usage: review_page.py <items.json> <out.html> <title> <help>
items.json: [{"group": "...", "id": "...", "src": "a/x.wav", "text": "...", "note": "..."}, ...]
Keys: up/down move, space plays, y/n mark, 1-9 tag, c copies all marks as JSON."""
import json
import sys
import html
items, out, title, helptext = json.load(open(sys.argv[1])), sys.argv[2], sys.argv[3], sys.argv[4]
key = out.rsplit("/", 1)[-1]
open(out, "w").write("""<!DOCTYPE html><html><head><meta charset="utf-8"><title>%(t)s</title><style>
body{font:13px -apple-system,sans-serif;margin:0;display:flex;height:100vh}#list{flex:1;overflow:auto;padding:10px 16px}
#side{width:300px;border-left:1px solid #ddd;padding:12px;font-size:12px;background:#fafafa}
.g{font-weight:600;margin:14px 0 4px;font-size:14px}.r{padding:3px 6px;border-radius:4px;cursor:pointer;display:flex;gap:10px}
.r.cur{background:#dbe8ff}.r .id{width:70px;color:#555}.r .m{width:30px;font-weight:700}.y{color:#080}.n{color:#b00}.r .x{color:#888}
kbd{border:1px solid #bbb;border-radius:3px;padding:0 4px;background:#fff}button{margin-top:10px}</style></head><body>
<div id="list"></div><div id="side"><b>%(t)s</b><p>%(h)s</p><p><kbd>↑</kbd><kbd>↓</kbd> move &nbsp;<kbd>space</kbd> play<br><kbd>y</kbd> yes / same &nbsp;<kbd>n</kbd> no / different<br><kbd>1</kbd>–<kbd>9</kbd> tag &nbsp;<kbd>0</kbd> clear</p>
<div id="stat"></div><button onclick="copyOut()">Copy results</button><pre id="out" style="white-space:pre-wrap"></pre></div>
<script>
const ITEMS=%(items)s, KEY="review:%(k)s";
let marks=JSON.parse(localStorage.getItem(KEY)||"{}"), cur=0, ac=new AudioContext(), cache={}, src=null, el=null;
const list=document.getElementById("list"); let lastG=null;
ITEMS.forEach((it,i)=>{ if(it.group!==lastG){const g=document.createElement("div");g.className="g";g.textContent=it.group;list.append(g);lastG=it.group}
 const r=document.createElement("div");r.className="r";r.id="r"+i;r.innerHTML=`<span class=m></span><span class=id>${it.id}</span><span>${it.text||""}</span><span class=x>${it.note||""}</span>`;
 r.onclick=()=>{cur=i;show();play()};list.append(r)});
function show(){document.querySelectorAll(".r").forEach((r,i)=>{r.classList.toggle("cur",i===cur);const m=marks[ITEMS[i].group+"|"+ITEMS[i].id];const e=r.querySelector(".m");e.textContent=m||"";e.className="m "+(m==="y"?"y":m==="n"?"n":"")});
 document.getElementById("r"+cur).scrollIntoView({block:"nearest"});document.getElementById("stat").textContent=Object.keys(marks).length+" of "+ITEMS.length+" marked"}
async function play(){const it=ITEMS[cur];if(src){try{src.stop()}catch(e){}}if(el)el.pause();ac.resume();
 const want=cur; let buf; try{buf=await load(it.src)}catch(e){delete cache[it.src];if(el)el.pause();el=new Audio(it.src);el.play();return} if(want!==cur) return;
 src=ac.createBufferSource();src.buffer=buf;src.connect(ac.destination);src.start();
 const nx=ITEMS[cur+1];if(nx)load(nx.src)}
function load(u){return cache[u]||(cache[u]=fetch(u).then(r=>r.arrayBuffer()).then(b=>ac.decodeAudioData(b)))}
function mark(v){const k=ITEMS[cur].group+"|"+ITEMS[cur].id;if(v)marks[k]=v;else delete marks[k];localStorage.setItem(KEY,JSON.stringify(marks));if(cur<ITEMS.length-1)cur++;show();if(v)play()}
document.onkeydown=e=>{if(e.key==="ArrowDown"){cur=Math.min(ITEMS.length-1,cur+1);show();e.preventDefault()}else if(e.key==="ArrowUp"){cur=Math.max(0,cur-1);show();e.preventDefault()}
 else if(e.key===" "){play();e.preventDefault()}else if(e.key==="y"||e.key==="n")mark(e.key);else if(e.key>="1"&&e.key<="9")mark(e.key);else if(e.key==="0")mark(null);else if(e.key==="c")copyOut()};
function copyOut(){const o={};for(const k in marks){const[g,id]=k.split("|");(o[g]=o[g]||{})[id]=marks[k]}const s=JSON.stringify(o);navigator.clipboard.writeText(s).catch(()=>{});document.getElementById("out").textContent="Copied:\\n"+s}
show();
</script></body></html>""" % {"t": html.escape(title), "h": html.escape(helptext), "items": json.dumps(items), "k": key})
print("wrote", out, len(items), "items")
