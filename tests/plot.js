'use strict'
const assert=require('node:assert/strict')
const vm=require('node:vm'),fs=require('node:fs')
const {expression,interval,tracePlot,drawPlot}=vm.runInNewContext(fs.readFileSync(__dirname+'/../src/inkplot.js','utf8')+'\n;({expression,interval,tracePlot,drawPlot})')
for(const [eq,x,y] of [
 ['arcsin(x)+arccos(x)',.3,Math.PI/2],['arctan(x)',1,Math.PI/4],
 ['cot(x)',Math.PI/4,1],['sec(x)',Math.PI/3,2],['csc(x)',Math.PI/6,2],
 ['2x',3,6],['2sin(x)',Math.PI/2,2],['(x+1)(x-1)',2,3],['2π+2pi',1,4*Math.PI],
 ['√（x⁴）÷2·3×x³',2,48],['cbrt(x)',-8,-2],['x^(1/3)',-8,-2],['x^(2/3)',-8,4],
 ['lg(10)+log10(100)',0,3],['-x^2',4,-16],['2^3^2',0,512],['1e-2x',100,1],
 ['x²+2x+1',-2,1],['√x',9,3],['3(x+1)²',2,27]
])assert.ok(Math.abs(expression(eq,'x')(x)-y)<1e-8,eq)
for(const eq of ['document.cookie','x.constructor','x + y','√','1.2.3','x=4','bad(x)','()','x'.repeat(500)])assert.throws(()=>expression(eq,'x'),eq)
assert.ok(Number.isNaN(expression('x^(1/2)','x')(-1)))
assert.equal(interval(['-pi','2*pi'])[1],2*Math.PI)
assert.throws(()=>interval(['x',4]))
console.log('[PASS] expressions, real radicals, precision, implicit products, invalid input')
for(const [f,lo,hi,pole] of [[x=>1/x,-1,1.03,0],[Math.tan,0,3,Math.PI/2],[x=>1/(x-.0034),-1,1,.0034]]){
 for(const scale of [0.00001,.01,50,200]){
  const lines=[]
  tracePlot(lo,hi,t=>[t,scale*f(t)],p=>lines.push(p))
  assert.ok(lines.length>=2)
  assert.ok(lines.every(p=>p.at(-1)[0]<=pole||p[0][0]>=pole))
 }
}
let steep=[]
tracePlot(-1,1,t=>[t,1e7*t],p=>steep.push(p))
assert.equal(steep.length,1)
console.log('[PASS] asymptotes and steep continuous line')
const strokes=new Map()
let path=[]
const ctx=new Proxy({
 beginPath(){path=[]},moveTo(x,y){path.push([x,y])},lineTo(x,y){path.push([x,y])},
 stroke(){if(path.length>100)strokes.set(this.strokeStyle,path)}
},{get:(obj,k)=>obj[k]??(()=>{})})
const canvas={getContext:()=>ctx}
function draw(data){return drawPlot(canvas,{x:['-pi','pi'],y:[-3,3],...data})}
assert.match(draw({regions:[{range:[.29,.71],low:'1-sqrt(2)/2',high:'x'}]}),/交叉/)
for(const v of ['x','y']){
 strokes.clear()
 draw({x:[0,2],y:[0,2],equal:false,regions:[{var:v,low:v+'^2',high:v}]})
 const blue=strokes.get('#1168ba'),orange=strokes.get('#d75124')
 assert.ok(blue && orange)
 const i=blue.findIndex(p=>v==='x'?p[0]>390:p[1]<224)
 assert.ok(i>0)
 assert.ok(v==='x'?blue[i][1]<orange[i][1]:blue[i][0]>orange[i][0])
}
console.log('[PASS] original curve colors after both x- and y-boundary crossings')
for(const data of [
 {parametric:[{x:'2cos(t)',y:'sin(t)',range:[0,'2pi']}]},
 {polar:[{r:'1+cos(θ)',fill:true},{r:2,inner:1,range:[0,'π/2']}]},
 {segments:[{from:[0,0],to:[1,1],arrow:true},{points:[[0,0],[1,0],[1,1]],closed:true,dashed:true}]},
 {curves:[{expr:'tan(x)'},{expr:'1/x'},{expr:'x^(1/3)'}]},
 {curves:[{expr:'√(1-x²)',range:[-1,1]}]}
])draw(data)
console.log('[PASS] parametric, polar, vectors, region crossing and endpoints')
