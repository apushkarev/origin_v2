'use strict';
const $=id=>document.getElementById(id), D=JSON.parse($('measurements').textContent);
const methods={
 original:['Unadjusted','Default Sun profile, As shot camera balance, no tone adjustment.'],
 current:['Origin 0.3','Current four-zone implementation. Shadows raised and Highlights lowered. Blacks and Whites stay at zero.'],
 wide:['Global · 4 stops','A broad exposure mask evaluated on each pixel. No blur or local adaptation.'],
 guided:['Guided · 0.55','The proposed self-guided log Y mask. Local standard deviation 0.55 EV.'],
 surface:['Surface · 0.55','Surface-blur approximation. Samples at least 0.55 EV away have zero weight.'],
 soft:['Surface · 1.10','A wider surface-blur approximation with half weight at a 0.55 EV difference.'],
 fine:['Guided · 0.30','More edge protection with a smaller guided-filter threshold.'],
 adapt:['Guided · guarded','The 0.55 EV filter with reduced smoothing across high-variance windows.']
};
const tips={
 'P8221257.ORF':['Trees against the sky','Check the treetops and the shaded foliage left of the pavilion.'],
 'DSC_5630.NEF':['Backlight on the water','Inspect the hair, cloud boundary and handrail. Recovery is off.'],
 '_7310009.ORF':['Brick and deep shade','Look at the dark brickwork, roof edge and distant ships.'],
 'DSC_6010.NEF':['Glass and reflections','Inspect the handle, the pale water and the tea pot in shadow.']
};
const options=Object.entries(methods).map(([id,[name]])=>'<option value="'+id+'">'+name+'</option>').join('');
$('a').innerHTML=$('b').innerHTML=options;
$('a').value='current';$('b').value='soft';
const imgURI=bytes=>'data:image/jpeg;base64,'+bytes;
let num=0,zoom=false,pos=50;
const split=$('split');
function renderSplit(v){
 pos=Math.min(100,Math.max(0,v));
 split.style.setProperty('--pct',pos+'%');
 split.setAttribute('aria-valuenow',Math.round(pos));
 $('rail').hidden=pos===0||pos===100;
 $('labelA').hidden=pos<20;$('labelB').hidden=pos>80;
 for(const [id,v] of [['aa',100],['ab',50],['bb',0]])$(id).classList.toggle('active',v===pos);
}
function size(){
 const p=D.photos[num],ratio=p.width/p.height;
 split.style.aspectRatio=ratio;split.style.width=Math.floor(Math.min(split.parentElement.clientWidth,Math.max(480,innerHeight*.65)*ratio))+'px';
 plot();
}
function zoomTo(state,x=50,y=50) {
 zoom=state;
 split.style.setProperty('--zoom',zoom?2:1);
 split.style.setProperty('--origin',x+'% '+y+'%');
 $('zoom').classList.toggle('active',zoom);$('fit').classList.toggle('active',!zoom);
}
function changePos(e){const r=split.getBoundingClientRect();renderSplit(100*(e.clientX-r.left)/r.width)}
split.onpointerdown=e=>{split.setPointerCapture(e.pointerId);changePos(e)};
split.onpointermove=e=>{if(split.hasPointerCapture(e.pointerId))changePos(e)};
split.ondblclick=e=>{const r=split.getBoundingClientRect();zoomTo(true,100*(e.clientX-r.left)/r.width,100*(e.clientY-r.top)/r.height);renderSplit(50)};
split.onkeydown=e=>{let n=({ArrowLeft:pos-4,ArrowRight:pos+4,Home:0,End:100})[e.key];if(n!==undefined){e.preventDefault();renderSplit(n)}};
$('aa').onclick=()=>renderSplit(100);$('bb').onclick=()=>renderSplit(0);$('ab').onclick=()=>renderSplit(50);
$('zoom').onclick=()=>zoomTo(true);$('fit').onclick=()=>zoomTo(false);
$('swap').onclick=()=>{const a=$('a').value;$('a').value=$('b').value;$('b').value=a;update()};
function detail(r,matched){return matched?100+(r.fine-100)*r.fraction:r.fine}
function update(){
 const p=D.photos[num],a=$('a').value,b=$('b').value,matched=$('match').checked;
 $('file').textContent=p.name;$('dims').textContent=p.width+' × '+p.height;
 $('camera').textContent=p.camera;
 const tip=tips[p.name]||[p.name,'Inspect fine edges and local contrast.'];
 $('scene').textContent=tip[0];$('hint').textContent=tip[1];
 $('method').textContent=methods[b][1];
 for(const [key,letter] of [[a,'A'],[b,'B']]) {
   const r=p.results[key];
   $('im'+letter).src=imgURI((matched&&r.matched)||r.jpg);
   $('label'+letter).textContent=letter+' · '+methods[key][0];
   $('fine'+letter).textContent=detail(r,matched).toFixed(1)+'%';
 }
 const amount=k=>(p.results[k].absGain*(matched?p.results[k].fraction:1)).toFixed(3);
 $('amount').textContent='Mean absolute change in EV · A '+amount(a)+' / B '+amount(b)+'. Radius '+p.results.guided.radius+' px for local masks.';
 [...$('strip').children].forEach((t,i)=>t.classList.toggle('active',num===i));
 [...$('rows').children].forEach(t=>t.classList.toggle('mark',b===t.dataset.method));
 size();
}
for(const id of ['a','b','match'])$(id).onchange=update;
D.photos.forEach((p,i)=>{
 const button=document.createElement('button');button.title=p.name;button.setAttribute('aria-label',p.camera+' '+p.name);
 const pic=new Image();pic.src=imgURI(p.results.original.jpg);pic.alt=p.name;button.append(pic);
 button.onclick=()=>{num=i;zoomTo(false);update()};$('strip').append(button);
});
for(const key of Object.keys(methods).slice(1)){
 const t=D.tests[key],row=$('rows').insertRow();row.dataset.method=key;
 const mean=fn=>D.photos.reduce((v,p)=>v+fn(p.results[key]),0)/D.photos.length;
 const btn=document.createElement('button');btn.textContent=methods[key][0];
 btn.onclick=()=>{if($('a').value===key)$('a').value='current'===key?'original':'current';$('b').value=key;update();renderSplit(50);$('compare').scrollIntoView({block:'start'})};
 row.insertCell().append(btn);
 for(const str of [mean(r=>detail(r,true)).toFixed(1)+'%',mean(r=>r.fine).toFixed(1)+'%',t.retention.toFixed(1)+'%',t.halo.toFixed(3),t.halo4.toFixed(3),(mean(r=>r.reverse)*10000).toFixed(1)])row.insertCell().textContent=str;
}
function sweep(){
 $('sweep').replaceChildren();
 for(const m of D.sweep.filter(m=>m.r===+$('radius').value)){
  const row=$('sweep').insertRow();if(m.sigma===.55)row.className='mark';
  for(const n of [m.sigma.toFixed(2),m.retention.toFixed(2)+'%',m.halo.toFixed(4),m.halo4.toFixed(4)])row.insertCell().textContent=n;
 }
}
$('radius').onchange=sweep;
function plot(){
 const s=+$('s').value,h=+$('h').value,w=+$('w').value;
 for(const id of ['s','h','w'])$(id+'v').textContent=(+$(id).value).toFixed(2)+' EV';
 const c=$('graph'),ctx=c.getContext('2d'),dpi=devicePixelRatio,W=c.clientWidth,H=c.clientHeight;
 c.width=W*dpi;c.height=H*dpi;ctx.scale(dpi,dpi);
 const smooth=t=>{let u=Math.max(0,Math.min(1,t));return u*u*(3-2*u)};
 const change=x=>smooth((x+10)/4)*(s*smooth(-x/w)+h*smooth(x/w));
 const slope=x=>1+(change(x+.0001)-change(x-.0001))/.0002;
 const X=x=>36+(x+10)*(W-50)/18,Y=y=>22+(4-y)*(H-55)/6.3;
 ctx.font='12px -apple-system, sans-serif';ctx.textAlign='right';ctx.lineWidth=1;
 for(let i=-2;i<=4;++i){
   ctx.strokeStyle=i===0?'#91969c':'#394047';ctx.beginPath();ctx.moveTo(X(-10),Y(i));ctx.lineTo(X(8),Y(i));ctx.stroke();
   ctx.fillStyle='#abb5be';ctx.fillText(i,27,Y(i)+4);
 }
 ctx.textAlign='center';
 for(let i=-10;i<=8;i+=W<500?3:2){
   ctx.fillText(i,X(i),H-13);ctx.strokeStyle=i===0?'#868e99':'#343b42';ctx.beginPath();ctx.moveTo(X(i),Y(-2));ctx.lineTo(X(i),Y(4));ctx.stroke();
 }
 ctx.textAlign='left';ctx.fillStyle='#ffc473';ctx.fillText('Gain (EV)',36,13);
 ctx.fillStyle='#82c9ed';ctx.fillText('Output slope',123,13);
 let min=Infinity;
 for(const [fn,color] of [[change,'#ffc473'],[slope,'#82c9ed']]){
   ctx.beginPath();ctx.strokeStyle=color;ctx.lineWidth=2;
   for(let i=0;i<=1800;++i){const x=-10+i*.01,v=fn(x);if(fn===slope)min=Math.min(min,v);if(i)ctx.lineTo(X(x),Y(v));else ctx.moveTo(X(x),Y(v))}
   ctx.stroke();
 }
 $('bounds').textContent='Minimum slope '+min.toFixed(2)+(min<0?' · tonal reversal':min<.25?' · low separation':' · increasing');
 $('bounds').className=min<.25?'warn':'';
}
for(const id of ['s','h','w'])$(id).oninput=plot;
function setWidth(width){$('s').value=.8;$('h').value=-.8;$('w').value=width;plot()}
$('narrow').onclick=()=>setWidth(1);$('reset').onclick=()=>setWidth(4);
window.addEventListener('resize',size);
update();renderSplit(50);sweep();
