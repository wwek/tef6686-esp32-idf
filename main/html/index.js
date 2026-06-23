let currentBand='FM';
let pollTimer=null;
let polling=false;
let currentStatus=null;
let currentQuality=null;
let uptimeBaseSeconds=null;
let uptimeBaseMillis=0;
let uptimeTimer=null;

function text(id,value){const el=document.getElementById(id);if(el)el.textContent=value}
function tr(key,vars){return window.I18N?I18N.t(key,vars):key}
function setConn(on){
document.getElementById('conn').className='dot'+(on?' on':'');
text('conntext',tr(on?'status_connected':'status_disconnected'));
}
function fmtFreq(freq,band){
if(!freq)return'--';
return band==='FM'?(freq/1000).toFixed(1):String(freq);
}
function unitFor(band){return band==='FM'?'MHz':'kHz'}
function formatUptime(seconds){
const total=Math.floor(Number(seconds));
if(!Number.isFinite(total)||total<0)return'--';
const days=Math.floor(total/86400);
const hours=Math.floor(total%86400/3600);
const minutes=Math.floor(total%3600/60);
const secs=total%60;
if(days)return days+'d '+hours+'h';
if(hours)return hours+'h '+minutes+'m';
if(minutes)return minutes+'m '+secs+'s';
return secs+'s';
}
function setUptime(seconds){
uptimeBaseSeconds=Math.floor(Number(seconds));
uptimeBaseMillis=Date.now();
renderUptime();
}
function renderUptime(){
if(uptimeBaseSeconds===null||!Number.isFinite(uptimeBaseSeconds)){
text('uptime','--');
return;
}
const elapsed=Math.floor((Date.now()-uptimeBaseMillis)/1000);
text('uptime',formatUptime(uptimeBaseSeconds+elapsed));
}
function startUptime(){
if(uptimeTimer)return;
renderUptime();
uptimeTimer=setInterval(renderUptime,1000);
}
function stopUptime(){
if(!uptimeTimer)return;
clearInterval(uptimeTimer);
uptimeTimer=null;
}
function pct(value,min,max){
if(!Number.isFinite(value))return 0;
return Math.max(0,Math.min(100,((value-min)/(max-min))*100));
}
function meterClass(pctValue){
if(pctValue<20)return'bad';
if(pctValue<45)return'warn';
return'';
}
function updateStatus(d){
if(!d)return;
currentStatus=d;
currentBand=d.band||currentBand;
const freqEl=document.getElementById('freq');
freqEl.innerHTML=fmtFreq(d.freq,currentBand)+'<span class="unit">'+unitFor(currentBand)+'</span>';
freqEl.classList.toggle('empty',!d.freq);
text('band',currentBand);
text('tuned',tr(d.tuned?'yes':'no'));
text('stereo',tr(d.stereo?'yes':'no'));
text('seeking',tr(d.seeking?'yes':'no'));
if(Number.isFinite(d.level))updateLevel(d.level);
if(Number.isFinite(d.snr))updateSnr(d.snr);
}
function updateQuality(d){
if(!d)return;
currentQuality=d;
if(Number.isFinite(d.level))updateLevel(d.level);
if(Number.isFinite(d.snr))updateSnr(d.snr);
text('bw',d.bw?d.bw+' kHz':'--');
text('usn',Number.isFinite(d.usn)?String(d.usn):'--');
text('wam',Number.isFinite(d.wam)?String(d.wam):'--');
text('offset',Number.isFinite(d.offset)?String(d.offset):'--');
}
function updateLevel(value){
const p=pct(value,0,80);
const fill=document.getElementById('levelfill');
fill.style.width=p+'%';
fill.className='fill '+meterClass(p);
text('levelv',value.toFixed(1)+' dBf');
}
function updateSnr(value){
const p=pct(value,0,50);
const fill=document.getElementById('snrfill');
fill.style.width=p+'%';
fill.className='fill '+meterClass(p*0.8);
text('snrv',value+' dB');
}
function updateRds(d){
if(!d)return;
const ps=document.getElementById('rdsps');
ps.textContent=d.ps||'--------';
ps.className='rds-ps'+(d.ps&&d.ps!=='--------'?'':' empty');
text('rdsrt',d.rt||'');
text('rdspi','PI:'+(d.pi||'----'));
text('rdspty','PTY:'+(Number.isFinite(d.pty)?d.pty:'-'));
document.getElementById('rdstp').style.opacity=d.tp?1:.35;
document.getElementById('rdsta').style.opacity=d.ta?1:.35;
}
async function getJson(path,handler){
try{
const r=await fetch(path);
if(r.ok)handler(await r.json());
}catch(_e){}
}
function poll(){
if(polling)return;
polling=true;
fetch('/api/state')
.then(r=>{if(!r.ok)throw new Error('state');return r.json()})
.then(d=>{
setConn(true);
updateStatus(d.status);
updateQuality(d.quality);
updateRds(d.rds);
})
.catch(()=>setConn(false))
.finally(()=>{polling=false});
}
function startPoll(){
if(pollTimer)return;
poll();
pollTimer=setInterval(poll,3000);
}
function stopPoll(){
if(!pollTimer)return;
clearInterval(pollTimer);
pollTimer=null;
}

getJson('/api/version',d=>{
text('fw',d.version||'--');
text('branch',d.branch||'--');
text('builddate',d.date||'--');
setUptime(d.uptime_seconds);
startUptime();
});
document.addEventListener('visibilitychange',()=>{
if(document.hidden){
stopPoll();
stopUptime();
}else{
startPoll();
startUptime();
}
});
if(window.AuthBar)AuthBar.init({});
if(window.I18N){
I18N.init('status_title');
document.addEventListener('i18nchange',()=>{
if(currentStatus)updateStatus(currentStatus);
if(currentQuality)updateQuality(currentQuality);
});
}
startPoll();
