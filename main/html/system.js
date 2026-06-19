let currentSystemState=null;
let otaMessage={key:'system_ota_idle',vars:null,kind:''};
let rebootMessage={key:'',vars:null,kind:''};
let audioEnhancerMessage={key:'',vars:null,kind:''};
let otaUploadBusy=false;
let authToken=sessionStorage.getItem('adminToken')||'';
const busyButtons={};
let uptimeBaseSeconds=null;
let uptimeBaseMillis=0;
let uptimeTimer=null;

function tr(key,vars){return window.I18N?I18N.t(key,vars):key}

function setText(id,value){
document.getElementById(id).textContent=value===undefined||value===null||value===''?'--':String(value);
}

function setMessage(key,vars,kind){
otaMessage={key,vars:vars||null,kind:kind||''};
const el=document.getElementById('otaMsg');
el.textContent=tr(key,vars);
el.className='msg'+(kind?' '+kind:'');
}

function setLoginMessage(value,kind){
const el=document.getElementById('systemLoginMsg');
el.textContent=value||'';
el.className='msg'+(kind?' '+kind:'');
}
function setSystemRebootMessage(key,vars,kind){
rebootMessage={key:key||'',vars:vars||null,kind:kind||''};
const el=document.getElementById('systemRebootMsg');
el.textContent=key?tr(key,vars):'';
el.className='msg'+(kind?' '+kind:'');
}
function setAudioEnhancerMessage(key,vars,kind){
audioEnhancerMessage={key:key||'',vars:vars||null,kind:kind||''};
const el=document.getElementById('audioEnhancerMsg');
el.textContent=key?tr(key,vars):'';
el.className='msg'+(kind?' '+kind:'');
}

function setProgress(percent){
const value=Math.max(0,Math.min(100,percent));
document.getElementById('otaProgressFill').style.width=value+'%';
setText('otaProgress',value.toFixed(0)+'%');
}

function setBusy(id,on,busyKey){
const btn=document.getElementById(id);
btn.disabled=on;
if(on)busyButtons[id]=busyKey;
else delete busyButtons[id];
btn.textContent=on?tr(busyKey):tr(btn.getAttribute('data-i18n')||'');
}

function renderBusyButtons(){
Object.keys(busyButtons).forEach(id=>{
const btn=document.getElementById(id);
if(btn)btn.textContent=tr(busyButtons[id]);
});
}

function setOtaBusy(on){
otaUploadBusy=on;
const btn=document.getElementById('otaUploadBtn');
btn.disabled=on;
btn.textContent=on?tr('system_ota_uploading'):tr('system_ota_upload');
}

function setAuthState(on){
document.getElementById('systemLoginBox').classList.toggle('hidden',on);
document.getElementById('systemInfo').classList.toggle('hidden',!on);
}

function clearAuthSession(message){
authToken='';
sessionStorage.removeItem('adminToken');
setAuthState(false);
setOtaBusy(false);
setBusy('systemRebootBtn',false);
if(message)setLoginMessage(message,'warn');
}

async function login(){
const password=document.getElementById('systemLoginPassword').value;
setBusy('systemLoginBtn',true,'system_logging_in');
try{
const r=await fetch('/api/auth/login',{
method:'POST',
headers:{'Content-Type':'application/json'},
body:JSON.stringify({password})
});
const body=await r.json().catch(()=>({}));
if(!r.ok)throw new Error(body.error||r.statusText);
authToken=body.token||'';
sessionStorage.setItem('adminToken',authToken);
document.getElementById('systemLoginPassword').value='';
setLoginMessage('');
setAuthState(true);
loadSystem();
}catch(e){
setLoginMessage(e.message,'err');
}finally{
setBusy('systemLoginBtn',false);
}
}

function formatBytes(bytes){
const num=Number(bytes);
if(!Number.isFinite(num)||num<=0)return'--';
const units=['B','KiB','MiB','GiB'];
let value=num;
let unit=0;
while(value>=1024&&unit<units.length-1){
value/=1024;
unit++;
}
const digits=value>=100||unit===0?0:value>=10?1:2;
return value.toFixed(digits)+' '+units[unit];
}

function formatUptime(seconds){
const total=Math.floor(Number(seconds));
if(!Number.isFinite(total)||total<0)return'--';
const days=Math.floor(total/86400);
const hours=Math.floor(total%86400/3600);
const minutes=Math.floor(total%3600/60);
const secs=total%60;
const parts=[];
if(days)parts.push(days+'d');
if(hours||parts.length)parts.push(hours+'h');
if(minutes||parts.length)parts.push(minutes+'m');
parts.push(secs+'s');
return parts.join(' ');
}
function setUptime(seconds){
uptimeBaseSeconds=Math.floor(Number(seconds));
uptimeBaseMillis=Date.now();
renderUptime();
}
function renderUptime(){
if(uptimeBaseSeconds===null||!Number.isFinite(uptimeBaseSeconds)){
setText('uptime','--');
return;
}
const elapsed=Math.floor((Date.now()-uptimeBaseMillis)/1000);
setText('uptime',formatUptime(uptimeBaseSeconds+elapsed));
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

function formatYesNo(value){
return value?tr('yes'):tr('no');
}

function formatPsram(enabled,sizeBytes){
if(!enabled)return tr('disabled');
const size=formatBytes(sizeBytes);
return size==='--'?tr('enabled'):tr('enabled')+' ('+size+')';
}

function renderSystem(data){
currentSystemState=data;
setText('version','v'+data.version+' ('+data.commit+'@'+data.branch+' '+data.date+')');
setText('running',data.running_partition||'--');
setText('boot',data.boot_partition||'--');
setText('next',data.next_partition||'--');
setText('otaCurrent','v'+data.version+' ('+(data.running_partition||'--')+')');
setText('otaTarget',data.next_partition||'--');
setText('chip_model',data.chip_model||'--');
setText('chip_revision',data.chip_revision!==undefined?String(data.chip_revision):'--');
setText('cpu_cores',data.cpu_cores!==undefined?String(data.cpu_cores):'--');
setText('flash_size',formatBytes(data.flash_size_bytes));
setText('psram',formatPsram(data.psram_enabled,data.psram_size_bytes));
setText('free_heap',formatBytes(data.free_heap_bytes));
setText('minimum_free_heap',formatBytes(data.minimum_free_heap_bytes));
setUptime(data.uptime_seconds);
startUptime();
setText('audio_profile',data.audio_profile||'--');
setText('audio_enhancer_state',data.audio_enhancer_enabled!==undefined?formatYesNo(data.audio_enhancer_enabled):'--');
document.getElementById('audioEnhancerToggle').checked=!!data.audio_enhancer_enabled;
setText('wifi_mode',data.wifi_mode||'--');
setText('wifi_connected',data.wifi_connected!==undefined?formatYesNo(data.wifi_connected):'--');
setText('wifi_ip',data.wifi_ip||'--');
setText('wifi_ap_ssid',data.wifi_ap_active&&data.wifi_ap_ssid?data.wifi_ap_ssid:'--');
}

async function setAudioEnhancerEnabled(enabled){
if(!authToken){
clearAuthSession(tr('system_audio_enhancer_login_hint'));
return;
}
const toggle=document.getElementById('audioEnhancerToggle');
toggle.disabled=true;
setAudioEnhancerMessage('system_audio_enhancer_saving',null,'warn');
try{
const r=await fetch('/api/audio-enhancer',{
method:'POST',
headers:{'Content-Type':'application/json',Authorization:'Bearer '+authToken},
body:JSON.stringify({enabled})
});
const body=await r.json().catch(()=>({}));
if(!r.ok){
if(body.error==='auth_required'){
clearAuthSession(tr('system_login_again'));
return;
}
throw new Error(body.error||r.statusText);
}
if(currentSystemState)currentSystemState.audio_enhancer_enabled=!!body.audio_enhancer_enabled;
setText('audio_enhancer_state',formatYesNo(!!body.audio_enhancer_enabled));
toggle.checked=!!body.audio_enhancer_enabled;
setAudioEnhancerMessage('system_audio_enhancer_saved',null,'ok');
}catch(e){
toggle.checked=currentSystemState?!!currentSystemState.audio_enhancer_enabled:!enabled;
setAudioEnhancerMessage('system_audio_enhancer_failed',{error:e.message||'network'},'err');
}finally{
toggle.disabled=false;
}
}

async function loadSystem(){
if(!authToken)return;
try{
const r=await fetch('/api/system',{headers:{Authorization:'Bearer '+authToken}});
if(r.status===401){
clearAuthSession(tr('system_login_again'));
return;
}
if(!r.ok)throw new Error(r.statusText);
const d=await r.json();
renderSystem(d);
}catch(_e){}
}

function uploadOta(){
if(otaUploadBusy)return;
if(!authToken){
clearAuthSession(tr('system_ota_login_hint'));
return;
}

const input=document.getElementById('otaFile');
const file=input.files&&input.files[0];
if(!file){
setMessage('system_ota_no_file',null,'err');
return;
}
if(/_flash\.bin$/i.test(file.name||'')){
setMessage('system_ota_flash_file',null,'err');
return;
}

setOtaBusy(true);
setProgress(0);
setMessage('system_ota_uploading',null,'warn');

const xhr=new XMLHttpRequest();
xhr.open('POST','/api/ota');
xhr.setRequestHeader('Authorization','Bearer '+authToken);
xhr.setRequestHeader('Content-Type','application/octet-stream');
xhr.upload.onprogress=e=>{
if(e.lengthComputable)setProgress(e.loaded/e.total*100);
};
xhr.onload=()=>{
setOtaBusy(false);
let body={};
try{body=JSON.parse(xhr.responseText||'{}')}catch(_e){}
if(xhr.status>=200&&xhr.status<300&&body.ok){
setProgress(100);
setMessage('system_ota_written',{partition:body.partition||'--'},'ok');
document.getElementById('otaRebootBtn').classList.remove('hidden');
loadSystem();
return;
}
if(body.error==='auth_required'){
clearAuthSession(tr('system_login_again'));
return;
}
setMessage('system_ota_failed',{error:body.error||xhr.statusText||String(xhr.status)},'err');
};
xhr.onerror=()=>{
setOtaBusy(false);
setMessage('system_ota_failed',{error:'network'},'err');
};
xhr.send(file);
}

async function rebootDevice(){
if(!confirm(tr('system_ota_reboot_confirm')))return;
if(!authToken){
clearAuthSession(tr('system_ota_login_hint'));
return;
}
const r=await fetch('/api/reboot',{
method:'POST',
headers:{'Content-Type':'application/json',Authorization:'Bearer '+authToken},
body:JSON.stringify({confirm:'reboot'})
});
if(r.ok){
setMessage('system_ota_rebooting',null,'warn');
document.getElementById('otaRebootBtn').disabled=true;
return;
}
const body=await r.json().catch(()=>({}));
if(body.error==='auth_required'){
clearAuthSession(tr('system_login_again'));
return;
}
setMessage('system_ota_failed',{error:body.error||r.statusText},'err');
}

async function rebootSystem(){
if(!confirm(tr('system_reboot_confirm')))return;
if(!authToken){
clearAuthSession(tr('system_reboot_login_hint'));
return;
}
setBusy('systemRebootBtn',true,'system_rebooting');
setSystemRebootMessage('system_rebooting',null,'warn');
try{
const r=await fetch('/api/reboot',{
method:'POST',
headers:{'Content-Type':'application/json',Authorization:'Bearer '+authToken},
body:JSON.stringify({confirm:'reboot'})
});
if(r.ok){
setSystemRebootMessage('system_rebooting_msg',null,'warn');
return;
}
const body=await r.json().catch(()=>({}));
if(body.error==='auth_required'){
clearAuthSession(tr('system_login_again'));
return;
}
setSystemRebootMessage('system_reboot_failed',{error:body.error||r.statusText},'err');
setBusy('systemRebootBtn',false);
}catch(_e){
setSystemRebootMessage('system_reboot_failed',{error:'network'},'err');
setBusy('systemRebootBtn',false);
}
}

if(window.I18N){
I18N.init('system_title');
document.addEventListener('i18nchange',()=>{
if(currentSystemState)renderSystem(currentSystemState);
setMessage(otaMessage.key,otaMessage.vars,otaMessage.kind);
setSystemRebootMessage(rebootMessage.key,rebootMessage.vars,rebootMessage.kind);
setAudioEnhancerMessage(audioEnhancerMessage.key,audioEnhancerMessage.vars,audioEnhancerMessage.kind);
setOtaBusy(otaUploadBusy);
renderBusyButtons();
});
}

setAuthState(!!authToken);
document.getElementById('systemLoginBtn').addEventListener('click',login);
document.getElementById('systemLoginPassword').addEventListener('keydown',e=>{if(e.key==='Enter')login()});
document.getElementById('otaUploadBtn').addEventListener('click',uploadOta);
document.getElementById('otaRebootBtn').addEventListener('click',rebootDevice);
document.getElementById('systemRebootBtn').addEventListener('click',rebootSystem);
document.getElementById('audioEnhancerToggle').addEventListener('change',e=>setAudioEnhancerEnabled(e.target.checked));
document.addEventListener('visibilitychange',()=>{
if(document.hidden)stopUptime();
else startUptime();
});
loadSystem();
