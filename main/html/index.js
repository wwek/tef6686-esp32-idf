let currentBand='FM';
let pollTimer=null;
let polling=false;
let authToken=sessionStorage.getItem('adminToken')||'';

function text(id,value){const el=document.getElementById(id);if(el)el.textContent=value}
function setConn(on){
document.getElementById('conn').className='dot'+(on?' on':'');
text('conntext',on?'Connected':'Disconnected');
}
function fmtFreq(freq,band){
if(!freq)return'--';
return band==='FM'?(freq/1000).toFixed(1):String(freq);
}
function unitFor(band){return band==='FM'?'MHz':'kHz'}
function pct(value,min,max){
if(!Number.isFinite(value))return 0;
return Math.max(0,Math.min(100,((value-min)/(max-min))*100));
}
function levelColor(value){
if(value<20)return'var(--bad)';
if(value<45)return'var(--warn)';
return'var(--good)';
}
function updateStatus(d){
if(!d)return;
currentBand=d.band||currentBand;
text('freq',fmtFreq(d.freq,currentBand));
document.getElementById('freq').innerHTML=fmtFreq(d.freq,currentBand)+'<span class="unit">'+unitFor(currentBand)+'</span>';
text('band',currentBand);
text('tuned',d.tuned?'Yes':'No');
text('stereo',d.stereo?'Yes':'No');
text('seeking',d.seeking?'Yes':'No');
if(Number.isFinite(d.level))updateLevel(d.level);
if(Number.isFinite(d.snr))updateSnr(d.snr);
}
function updateQuality(d){
if(!d)return;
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
fill.style.background=levelColor(p);
text('levelv',value.toFixed(1)+' dBf');
}
function updateSnr(value){
const p=pct(value,0,50);
document.getElementById('snrfill').style.width=p+'%';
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
function setLoginState(on){
document.getElementById('loginBox').classList.toggle('hidden',on);
document.getElementById('settingsBox').classList.toggle('hidden',!on);
if(on){
loadSettings();
loadWifi();
loadAuthStatus();
}
}
function clearAuthSession(message){
authToken='';
sessionStorage.removeItem('adminToken');
setLoginState(false);
if(message)text('loginMsg',message);
}
async function apiPost(path,data,auth){
const headers={'Content-Type':'application/json'};
if(auth)headers.Authorization='Bearer '+authToken;
const r=await fetch(path,{method:'POST',headers,body:JSON.stringify(data)});
const json=await r.json().catch(()=>({}));
if(!r.ok)throw new Error(json.error||r.statusText);
return json;
}
async function login(){
const password=document.getElementById('loginPassword').value;
try{
const d=await apiPost('/api/auth/login',{password},false);
authToken=d.token||'';
sessionStorage.setItem('adminToken',authToken);
document.getElementById('loginPassword').value='';
text('loginMsg','');
setLoginState(true);
}catch(e){text('loginMsg',e.message)}
}
function fillSettings(d){
document.getElementById('setVolume').value=d.volume??'';
document.getElementById('setMuted').checked=!!d.muted;
document.getElementById('setDeemphasis').value=String(d.deemphasis_us??50);
document.getElementById('setFmBw').value=d.fm_bandwidth_khz??0;
document.getElementById('setAmBw').value=d.am_bandwidth_khz??4;
document.getElementById('setAgc').value=String(d.agc_index??0);
document.getElementById('setAntenna').value=String(d.antenna_index??0);
document.getElementById('setAudioMode').value=String(d.audio_mode??0);
document.getElementById('setSquelch').value=d.squelch_threshold_db??-1;
document.getElementById('setSoftFm').checked=!!d.softmute_fm;
document.getElementById('setSoftAm').checked=!!d.softmute_am;
document.getElementById('setIms').checked=!!d.ims_enabled;
document.getElementById('setEq').checked=!!d.eq_enabled;
document.getElementById('setAutoSq').checked=!!d.auto_squelch_enabled;
}
async function loadSettings(){
try{
const r=await fetch('/api/settings');
if(r.ok)fillSettings(await r.json());
const s=await fetch('/api/system');
if(s.ok){
const sys=await s.json();
if(sys.audio_profile)document.getElementById('setInputProfile').value=sys.audio_profile;
}
}catch(_e){}
}
async function loadWifi(){
try{
const r=await fetch('/api/wifi');
if(!r.ok)return;
const d=await r.json();
const state=(d.mode||'--')+' '+(d.connected?'connected':'not connected')+' '+(d.ip||d.ap_ssid||'');
text('wifiState',state.trim());
}catch(_e){}
}
async function loadAuthStatus(){
try{
const r=await fetch('/api/auth/status');
if(!r.ok)return;
const d=await r.json();
text('adminPasswordState',d.default_password_active?'default password active':'user password active');
}catch(_e){}
}
async function saveWifi(){
const ssid=document.getElementById('wifiSsid').value.trim();
const password=document.getElementById('wifiPassword').value;
if(!ssid){text('settingsMsg','Wi-Fi SSID required');return}
text('settingsMsg','Validating Wi-Fi...');
try{
const d=await apiPost('/api/wifi',{ssid,password},true);
const nextIp=d.ip||'';
text('settingsMsg',nextIp?'Wi-Fi saved. Reopen '+nextIp+' if this page disconnects.':'Wi-Fi saved. Reopen the device address if this page disconnects.');
document.getElementById('wifiPassword').value='';
loadWifi();
}catch(e){
text('settingsMsg',e.message);
if(e.message==='auth_required')clearAuthSession('Log in again.');
}
}
async function clearWifi(){
try{
await apiPost('/api/wifi',{clear:true},true);
document.getElementById('wifiSsid').value='';
document.getElementById('wifiPassword').value='';
text('settingsMsg','Wi-Fi STA config cleared.');
loadWifi();
}catch(e){
text('settingsMsg',e.message);
if(e.message==='auth_required')clearAuthSession('Log in again.');
}
}
async function saveSettings(){
const data={
volume:Number(document.getElementById('setVolume').value),
muted:document.getElementById('setMuted').checked,
deemphasis_us:Number(document.getElementById('setDeemphasis').value),
fm_bandwidth_khz:Number(document.getElementById('setFmBw').value),
am_bandwidth_khz:Number(document.getElementById('setAmBw').value),
agc_index:Number(document.getElementById('setAgc').value),
antenna_index:Number(document.getElementById('setAntenna').value),
audio_mode:Number(document.getElementById('setAudioMode').value),
squelch_threshold_db:Number(document.getElementById('setSquelch').value),
softmute_fm:document.getElementById('setSoftFm').checked,
softmute_am:document.getElementById('setSoftAm').checked,
ims_enabled:document.getElementById('setIms').checked,
eq_enabled:document.getElementById('setEq').checked,
auto_squelch_enabled:document.getElementById('setAutoSq').checked
};
try{
const d=await apiPost('/api/settings',data,true);
fillSettings(d);
text('settingsMsg','Saved');
}catch(e){
text('settingsMsg',e.message);
if(e.message==='auth_required')clearAuthSession('Log in again.');
}
}
async function changePassword(){
const newPassword=document.getElementById('newPassword').value;
const confirmPassword=document.getElementById('confirmPassword').value;
if(newPassword.length<4||newPassword.length>63){
text('settingsMsg','Password must be 4..63 characters');
return;
}
if(newPassword!==confirmPassword){
text('settingsMsg','Passwords do not match');
return;
}
try{
await apiPost('/api/auth/password',{new_password:newPassword},true);
document.getElementById('newPassword').value='';
document.getElementById('confirmPassword').value='';
text('adminPasswordState','user password active');
clearAuthSession('Password changed. Log in again.');
}catch(e){
text('settingsMsg',e.message);
if(e.message==='auth_required')clearAuthSession('Log in again.');
}
}
async function saveProfile(){
const profile=document.getElementById('setInputProfile').value;
try{
await apiPost('/api/audio-profile',{profile},true);
text('settingsMsg','Profile saved. Reboot required.');
}catch(e){
text('settingsMsg',e.message);
if(e.message==='auth_required')clearAuthSession('Log in again.');
}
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
});
document.getElementById('loginBtn').addEventListener('click',login);
document.getElementById('loginPassword').addEventListener('keydown',e=>{if(e.key==='Enter')login()});
document.getElementById('saveWifiBtn').addEventListener('click',saveWifi);
document.getElementById('clearWifiBtn').addEventListener('click',clearWifi);
document.getElementById('saveSettingsBtn').addEventListener('click',saveSettings);
document.getElementById('saveProfileBtn').addEventListener('click',saveProfile);
document.getElementById('changePasswordBtn').addEventListener('click',changePassword);
if(authToken)setLoginState(true);
document.addEventListener('visibilitychange',()=>{
if(document.hidden)stopPoll();
else startPoll();
});
startPoll();
