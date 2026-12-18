// A bounded arithmetic grammar. No dynamic JavaScript or property lookup.
function expression(source,variable) {
 const fail=()=>{throw Error('请检查算式 '+String(source).slice(0,50))}
 if(typeof source==='number')source=String(source)
 if(typeof source!=='string'||source.length>180)fail()
 const chars={'π':'pi','θ':'theta','−':'-','×':'*','·':'*','÷':'/','（':'(','）':')','√':'sqrt','∛':'cbrt'}
 const input=source.toLowerCase().replace(/[πθ−×·÷（）√∛]/g,c=>chars[c])
  .replace(/[⁰¹²³⁴⁵⁶⁷⁸⁹]+/g,s=>'^'+[...s].map(c=>'⁰¹²³⁴⁵⁶⁷⁸⁹'.indexOf(c)).join(''))
  .replaceAll('**','^').trim()
 const funcs=new Map(['sin','cos','tan','sqrt','cbrt','abs','exp','log','log10','asin','acos','atan','sinh','cosh','tanh'].map(k=>[k,Math[k]]))
 funcs.set('ln',Math.log);funcs.set('lg',Math.log10)
 for(const name of ['sin','cos','tan'])funcs.set('arc'+name,Math['a'+name])
 funcs.set('cot',v=>1/Math.tan(v));funcs.set('sec',v=>1/Math.cos(v));funcs.set('csc',v=>1/Math.sin(v))
 funcs.set('sqrt',v=>Math.sqrt(v<0&&v>-1e-13?0:v))
 const tokens=[]
 const lexer=/\s+|(?:\d+\.?\d*|\.\d+)(?:e[+-]?\d+)?|log10|sinh|cosh|tanh|arcsin|arccos|arctan|cot|sec|csc|asin|acos|atan|sin|cos|tan|sqrt|cbrt|abs|exp|log|ln|lg|theta|pi|[etxy()+*/^-]/gy
 for(let i=0;i<input.length;){
  const m=lexer.exec(input)
  if(!m||tokens.length>128)fail()
  i=lexer.lastIndex
  if(!m[0].trim())continue
  const t=m[0],prev=tokens.at(-1)
  if(Number.isFinite(+t)&&Number.isFinite(+prev))fail()
  if(prev&&(/^[a-z0-9.]/.test(prev)||prev===')')&&!funcs.has(prev)&&(/^[a-z0-9.]/.test(t)||t==='('))tokens.push('*')
  tokens.push(t)
 }
 // Real powers for negative bases only when the exponent matches a small odd denominator.
 function power(x,y){
  if(x<0&&!Number.isInteger(y)){
   for(let d=3;d<=63;d+=2){
    const n=Math.round(y*d)
    if(Math.abs(y*d-n)<1e-12)return (n%2?-1:1)*((-x)**y)
   }
  }
  return x**y
 }
 let pos=0
 function parse(min=0) {
  const t=tokens[pos++]
  let f
  if(t===undefined)fail()
  if(t==='-'){const g=parse(3);f=x=>-g(x)}
  else if(t==='+')f=parse(3)
  else if(t==='('){f=parse();if(tokens[pos++]!==')')fail()}
  else if(t===variable||(variable==='theta'&&t==='t'))f=x=>x
  else if(t==='pi')f=()=>Math.PI
  else if(t==='e')f=()=>Math.E
  else if(funcs.has(t)){
   const fn=funcs.get(t)
   if(tokens[pos]!=='('&&t!=='sqrt'&&t!=='cbrt')fail()
   const g=parse(tokens[pos]==='('?4:3)
   f=x=>fn(g(x))
  }else if(Number.isFinite(+t))f=()=>+t
  else fail()
  while(pos<tokens.length) {
   const op=tokens[pos],prec=op==='^'?3:op==='*'||op==='/'?2:op==='+'||op==='-'?1:0
   if(!prec||prec<min)break
   pos++
   const l=f,r=parse(prec+(op!=='^'))
   f=op==='+'?x=>l(x)+r(x):op==='-'?x=>l(x)-r(x):op==='*'?x=>l(x)*r(x):op==='/'?x=>l(x)/r(x):x=>power(l(x),r(x))
  }
  return f
 }
 const fn=parse()
 if(pos!==tokens.length)fail()
 return fn
}
function constant(s){
 const n=typeof s==='number'?s:expression(s,null)()
 if(!Number.isFinite(n)||Math.abs(n)>1e7)throw Error('坐标超出范围')
 return n
}
function interval(a){
 if(!Array.isArray(a)||a.length!==2)throw Error('请填写两个区间端点')
 const [l,r]=a.map(constant)
 if(r-l<1e-7)throw Error('区间端点须递增')
 return [l,r]
}
// Inspect midpoints in both screen and function space. Straight steep lines
// have zero interpolation error. A pole keeps diverging under subdivision.
function tracePlot(start,end,evaluate,emit){
 let current=[],budget=11000,count=0
 const flush=()=>{
  if(current.length>1){emit(current);count++}
  current=[]
 }
 const read=t=>{
  if(--budget<0)throw Error('曲线变化过快，请缩小取值范围')
  const p=evaluate(t)
  return p&&p.every(Number.isFinite)?p:null
 }
 function walk(a,p,b,q,depth){
  const m=(a+b)/2,r=read(m)
  if(!p&&!r&&!q){flush();return}
  let split=!p||!q||!r
  if(!split)for(let j=0;j<p.length;j++){
   const d=Math.abs(r[j]-(p[j]+q[j])/2)
   if(d>.35 || (d>1e-11&&d>Math.abs(p[j]-q[j])*.45)){split=true;break}
  }
  if(split&&depth<10){walk(a,p,m,r,depth+1);walk(m,r,b,q,depth+1);return}
  if(!p||!q||!r||split&&p.some((v,j)=>Math.abs(v-q[j])>2)){flush();return}
  if(!current.length)current.push(p)
  current.push(q)
 }
 let t=start,p=read(t)
 for(let i=1;i<=600;i++){
  const u=i===600?end:start+(end-start)*i/600,q=read(u)
  walk(t,p,u,q,0);p=q;t=u
 }
 flush()
 if(!count)throw Error('当前区间内没有可绘制的连续实数值')
}
function drawPlot(canvas,spec) {
 const [xmin,xmax]=interval(spec.x),[ymin,ymax]=interval(spec.y)
 const {regions=[],curves=[],parametric=[],polar=[],segments=[],points=[]}=spec
 const sets=[regions,curves,parametric,polar]
 const nCurves=sets.reduce((n,a)=>n+a.length,0)
 if(![...sets,segments,points].every(Array.isArray)||nCurves>12||segments.length>40||points.length>20||!(nCurves+segments.length))
  throw Error('每图最多 12 组曲线、40 条辅助线和 20 个点')
 const colors=['#1168ba','#d75124','#8051bd','#087c65','#a62d58','#586676']
 const labels=new Map(),lines=[],areas=[]
 const color=label=>{
  label=String(label).slice(0,100).replace(/\^2(?!\d)/g,'²').replaceAll('*','·').replaceAll('sqrt','√').replaceAll('pi','π')
  if(!labels.has(label))labels.set(label,colors[labels.size%colors.length])
  return labels.get(label)
 }
 const W=640,H=510,L=74,R=604,T=70,B=456
 const scale=Math.min((R-L)/(xmax-xmin),(B-T)/(ymax-ymin))
 const sx=(R-L)/(xmax-xmin),sy=(B-T)/(ymax-ymin)
 const equal=spec.equal??(Math.max(sx,sy)/scale<=2.2)
 const width=equal?scale*(xmax-xmin):R-L,height=equal?scale*(ymax-ymin):B-T
 const x0=(L+R-width)/2,y0=(T+B-height)/2
 const X=x=>x0+(x-xmin)*width/(xmax-xmin),Y=y=>y0+(ymax-y)*height/(ymax-ymin)
 const xy=p=>{
  if(!Array.isArray(p)||p.length<2)throw Error('坐标应为 [x,y]')
  return [X(constant(p[0])),Y(constant(p[1]))]
 }
 function trace(item,range,sample,inks,fill=false){
  tracePlot(...range,sample,rows=>{
   const paths=inks.map((ink,j)=>{
    const path=rows.map(r=>[r[2*j],r[2*j+1]])
    if(ink)lines.push([path,ink,item.dashed])
    return path
   })
   if(fill)areas.push(paths.length===1?paths[0]:paths[0].concat([...paths[1]].reverse()))
  })
 }
 const warnings=new Set()
 function cartesian(item,region) {
  const v=item.var||'x'
  if(v!=='x'&&v!=='y')throw Error('自变量只能是 x 或 y')
  const span=v==='x'?[xmin,xmax]:[ymin,ymax]
  const [lo,hi]=interval(item.range||span),start=Math.max(lo,span[0]),end=Math.min(hi,span[1])
  if(start>=end)throw Error('绘图区间在视野之外')
  const values=region?[item.low,item.high]:[item.expr]
  const f=values.map(e=>expression(e,v)),inks=values.map(e=>color((v==='x'?'y = ':'x = ')+String(e)))
  const map=(t,u)=>v==='x'?[X(t),Y(u)]:[X(u),Y(t)]
  trace(item,[start,end],t=>{
   const a=f[0](t)
   if(!region)return map(t,a)
   const b=f[1](t)
   // Follow each named boundary through intersections. The return path of
   // the filled polygon follows the second boundary in reverse.
   if(a-b>1e-9)warnings.add('部分上下界交叉，已按两条边界之间的区域着色，请核对区间。')
   return [...map(t,a),...map(t,b)]
  },inks,region)
 }
 regions.forEach(r=>cartesian(r,true));curves.forEach(r=>cartesian(r,false))
 for(const item of parametric){
  const x=expression(item.x,'t'),y=expression(item.y,'t')
  trace(item,interval(item.range||[0,2*Math.PI]),t=>[X(x(t)),Y(y(t))],
   [color(item.label||'('+item.x+', '+item.y+')')],item.fill===true)
 }
 for(const item of polar){
  const outer=expression(item.r,'theta'),inner=expression(item.inner??0,'theta')
  const fill=item.fill===true||item.inner!=null
  trace(item,interval(item.range||[0,2*Math.PI]),t=>{
   const pt=r=>[X(r*Math.cos(t)),Y(r*Math.sin(t))]
   return fill?[...pt(outer(t)),...pt(inner(t))]:pt(outer(t))
  },[color(item.label||'r = '+item.r),...(fill?[item.inner!=null?color('r = '+item.inner):null]:[])],fill)
 }
 for(const s of segments){
  const list=Array.isArray(s)?s:s.points||[s.from||s.a,s.to||s.b]
  if(!Array.isArray(list)||list.length<2||list.length>64)throw Error('请给出 2 至 64 个折线顶点')
  const path=list.map(xy)
  if(s.closed||s.fill)path.push(path[0])
  if(s.fill)areas.push(path)
  lines.push([path,s.dashed?'#66778c':'#194f87',s.dashed,s.arrow])
 }
 if(labels.size>24)throw Error('曲线标签过多')
 const footer=Math.ceil(labels.size/2)*35
 canvas.width=W*2;canvas.height=(H+footer)*2
 const c=canvas.getContext('2d')
 c.scale(2,2);c.fillStyle='white';c.fillRect(0,0,W,H+footer)
 function path(pts,ink,w=1,fill=false){
  c.beginPath();c.moveTo(...pts[0]);for(let i=1;i<pts.length;i++)c.lineTo(...pts[i])
  if(fill){c.closePath();c.fillStyle=ink;c.fill()}
  else {c.lineWidth=w;c.strokeStyle=ink;c.stroke()}
 }
 function text(s,x,y,size=18,align='center',ink='#364961',max=100,font='"Segoe UI","Microsoft YaHei"'){
  c.font=size+'px '+font;c.fillStyle=ink;c.textAlign=align;c.textBaseline='middle';c.fillText(s,x,y,max)
 }
 function ticks(min,max){
  const raw=(max-min)/5,b=10**Math.floor(Math.log10(raw))
  const step=([1,2,2.5,5,10].find(n=>n*b>=raw)||10)*b
  return Array.from({length:10},(_,i)=>(Math.ceil(min/step)+i)*step).filter(k=>k<=max+step*1e-7)
 }
 text(String(spec.title||'函数图像').slice(0,45),W/2,30,25,'center','#182f49',570)
 const ax=X(Math.min(xmax,Math.max(0,xmin))),ay=Y(Math.min(ymax,Math.max(0,ymin)))
 for(const x of ticks(xmin,xmax)){
  path([[X(x),y0],[X(x),y0+height]],'#e0e8f0')
  text(String(+x.toPrecision(6)),X(x),y0+height+21,18,'center','#506681',64)
 }
 for(const y of ticks(ymin,ymax)){
  path([[x0,Y(y)],[x0+width,Y(y)]],'#e0e8f0')
  text(String(+y.toPrecision(6)),x0-10,Y(y),18,'right','#506681',58)
 }
 c.save();c.beginPath();c.rect(x0-1,y0-1,width+2,height+2);c.clip()
 for(const a of areas){path(a,'#85dbcf99',0,true);path(a,'#319483',1.6)}
 for(const [p,ink,dash,arrow] of lines){
  if(dash)c.setLineDash([8,6])
  path(p,ink,dash?2.2:3.6)
  if(dash)c.setLineDash([])
  if(arrow){
   const [x,y]=p.at(-1),[u,v]=p.at(-2),angle=Math.atan2(y-v,x-u)
   const tip=a=>[x-16*Math.cos(a),y-16*Math.sin(a)]
   path([[x,y],tip(angle-.4),tip(angle+.4)],ink,0,true)
  }
 }
 c.restore()
 const axis='#35445c'
 path([[x0,ay],[x0+width+8,ay]],axis,1.8)
 path([[ax,y0+height],[ax,y0-8]],axis,1.8)
 path([[x0+width-2,ay-5],[x0+width+9,ay],[x0+width-2,ay+5]],axis,0,true)
 path([[ax-5,y0+2],[ax,y0-9],[ax+5,y0+2]],axis,0,true)
 text('x',x0+width+21,ay,24,'center',axis,30,'Cambria Math')
 text('y',ax+17,y0-12,24,'center',axis,30,'Cambria Math')
 for(const p of points){
  if(!Array.isArray(p))throw Error('请检查标注点坐标')
  const x=constant(p[0]),y=constant(p[1]),name=p[2]
  if(x<xmin||x>xmax||y<ymin||y>ymax)continue
  c.beginPath();c.arc(X(x),Y(y),5.5,0,Math.PI*2);c.fillStyle='#1d314a';c.fill()
  if(name){
   const left=X(x)>W*.64||Math.abs(X(x)-ax)<15
   text(String(name).slice(0,20),X(x)+(left?-12:12),Y(y)-16,21,left?'right':'left',axis,Math.min(160,left?X(x)-14:W-X(x)-14),'Cambria Math,"Microsoft YaHei"')
  }
 }
 let n=0
 for(const [label,ink] of labels){
  const x=35+n%2*304,y=H+Math.floor(n/2)*35+7
  path([[x,y],[x+34,y]],ink,4);text(label,x+44,y,21,'left','#20334b',235,'Cambria Math');n++
 }
 return [...warnings].join(' ')
}
function plotCard(parent,src) {
 const card=add(parent,'div','plot','')
 const canvas=add(card,'canvas','','')
 const error=add(card,'div','err','')
 const buttons=add(card,'div','row','')
 const edit=add(buttons,'button','grow','编辑函数')
 const insert=add(buttons,'button','primary','插入当前层')
 const pane=add(card,'div','','')
 const input=add(pane,'textarea','','');input.spellcheck=false;input.maxLength=8192;input.rows=8
 input.value=src.trim()
 const redraw=add(pane,'button','','本地重绘')
 edit.onclick=()=>{pane.hidden=!pane.hidden}
 function render(){
  try{
   if(input.value.length>8192)throw Error('图形参数过长')
   const spec=JSON.parse(input.value)
   error.textContent=drawPlot(canvas,spec)
   insert.disabled=false;canvas.hidden=false;pane.hidden=true
   input.value=JSON.stringify(spec,null,2)
  }catch(e){
   error.textContent='未能绘图 · '+e.message.slice(0,96);canvas.hidden=true;insert.disabled=true;pane.hidden=false
  }
 }
 input.oninput=()=>{insert.disabled=true}
 redraw.onclick=render
 insert.onclick=()=>post('insert',{png:canvas.toDataURL('image/png').split(',')[1]})
 render()
}
