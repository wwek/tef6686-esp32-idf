let authToken=sessionStorage.getItem('adminToken')||'';

function text(id,value){const el=document.getElementById(id);if(el)el.textContent=value}
function msg(id,value,kind){
const el=document.getElementById(id);
if(!el)return;
el.textContent=value||'';
el.className='msg'+(kind?' '+kind:'');
}
function setBusy(id,on,busyText){
const btn=document.getElementById(id);
if(!btn)return;
if(!btn.dataset.label)btn.dataset.label=btn.textContent;
btn.disabled=on;
btn.textContent=on?busyText:btn.dataset.label;
}
function clearMessages(){
['loginMsg','profileMsg','wifiMsg','passwordMsg','rebootMsg','tunerMsg'].forEach(id=>msg(id,''));
}
function setLoginState(on){
document.getElementById('loginBox').classList.toggle('hidden',on);
document.getElementById('settingsBox').classList.toggle('hidden',!on);
text('adminSummary',on?'Web Admin active':'Web Admin');
if(on){
clearMessages();
loadSettings();
loadWifi();
loadAuthStatus();
}
}
function clearAuthSession(message){
authToken='';
sessionStorage.removeItem('adminToken');
setLoginState(false);
if(message)msg('loginMsg',message,'warn');
}
function logout(){
clearAuthSession('Logged out.');
}
async function apiPost(path,data,auth){
const headers={'Content-Type':'application/json'};
if(auth)headers.Authorization='Bearer '+authToken;
const r=await fetch(path,{method:'POST',headers,body:JSON.stringify(data)});
const json=await r.json().catch(()=>({}));
if(!r.ok)throw new Error(json.error||r.statusText);
return json;
}
function handleAuthError(e,id){
msg(id,e.message,'err');
if(e.message==='auth_required')clearAuthSession('Log in again.');
}
function readNumber(id,label){
const el=document.getElementById(id);
const raw=el.value.trim();
if(raw==='')throw new Error(label+' required');
const value=Number(raw);
if(!Number.isFinite(value))throw new Error(label+' must be a number');
return value;
}
async function login(){
const password=document.getElementById('loginPassword').value;
setBusy('loginBtn',true,'Logging in...');
try{
const d=await apiPost('/api/auth/login',{password},false);
authToken=d.token||'';
sessionStorage.setItem('adminToken',authToken);
document.getElementById('loginPassword').value='';
msg('loginMsg','');
setLoginState(true);
}catch(e){
msg('loginMsg',e.message,'err');
}finally{
setBusy('loginBtn',false);
}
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
text('sessionState',d.default_password_active?'Logged in with default password':'Logged in');
}catch(_e){}
}
async function saveWifi(){
const ssid=document.getElementById('wifiSsid').value.trim();
const password=document.getElementById('wifiPassword').value;
if(!ssid){msg('wifiMsg','Wi-Fi SSID required','err');return}
setBusy('saveWifiBtn',true,'Saving...');
msg('wifiMsg','Validating Wi-Fi...','warn');
try{
const d=await apiPost('/api/wifi',{ssid,password},true);
const nextIp=d.ip||'';
msg('wifiMsg',nextIp?'Wi-Fi saved. Reopen '+nextIp+' if this page disconnects.':'Wi-Fi saved.','ok');
document.getElementById('wifiPassword').value='';
loadWifi();
}catch(e){
handleAuthError(e,'wifiMsg');
}finally{
setBusy('saveWifiBtn',false);
}
}
async function clearWifi(){
setBusy('clearWifiBtn',true,'Clearing...');
try{
await apiPost('/api/wifi',{clear:true},true);
document.getElementById('wifiSsid').value='';
document.getElementById('wifiPassword').value='';
msg('wifiMsg','Wi-Fi STA config cleared.','ok');
loadWifi();
}catch(e){
handleAuthError(e,'wifiMsg');
}finally{
setBusy('clearWifiBtn',false);
}
}
async function saveSettings(){
let data;
try{
data={
volume:readNumber('setVolume','Volume'),
muted:document.getElementById('setMuted').checked,
deemphasis_us:readNumber('setDeemphasis','Deemphasis'),
fm_bandwidth_khz:readNumber('setFmBw','FM bandwidth'),
am_bandwidth_khz:readNumber('setAmBw','AM bandwidth'),
agc_index:readNumber('setAgc','AGC'),
antenna_index:readNumber('setAntenna','Antenna'),
audio_mode:readNumber('setAudioMode','Audio mode'),
squelch_threshold_db:readNumber('setSquelch','Squelch'),
softmute_fm:document.getElementById('setSoftFm').checked,
softmute_am:document.getElementById('setSoftAm').checked,
ims_enabled:document.getElementById('setIms').checked,
eq_enabled:document.getElementById('setEq').checked,
auto_squelch_enabled:document.getElementById('setAutoSq').checked
};
}catch(e){
msg('tunerMsg',e.message,'err');
return;
}
setBusy('saveSettingsBtn',true,'Saving...');
try{
const d=await apiPost('/api/settings',data,true);
fillSettings(d);
msg('tunerMsg','Tuner settings saved.','ok');
}catch(e){
handleAuthError(e,'tunerMsg');
}finally{
setBusy('saveSettingsBtn',false);
}
}
async function changePassword(){
const newPassword=document.getElementById('newPassword').value;
const confirmPassword=document.getElementById('confirmPassword').value;
if(newPassword.length<4||newPassword.length>63){
msg('passwordMsg','Password must be 4..63 characters','err');
return;
}
if(newPassword!==confirmPassword){
msg('passwordMsg','Passwords do not match','err');
return;
}
setBusy('changePasswordBtn',true,'Changing...');
try{
await apiPost('/api/auth/password',{new_password:newPassword},true);
document.getElementById('newPassword').value='';
document.getElementById('confirmPassword').value='';
text('adminPasswordState','user password active');
clearAuthSession('Password changed. Log in again.');
}catch(e){
handleAuthError(e,'passwordMsg');
}finally{
setBusy('changePasswordBtn',false);
}
}
async function saveProfile(){
const profile=document.getElementById('setInputProfile').value;
const data=profile==='default'?{clear:true}:{profile};
setBusy('saveProfileBtn',true,'Saving...');
try{
await apiPost('/api/audio-profile',data,true);
msg('profileMsg','Profile saved. Reboot required.','ok');
}catch(e){
handleAuthError(e,'profileMsg');
}finally{
setBusy('saveProfileBtn',false);
}
}
async function rebootDevice(){
if(!confirm('Reboot device now?'))return;
setBusy('rebootBtn',true,'Rebooting...');
try{
await apiPost('/api/reboot',{confirm:'reboot'},true);
msg('rebootMsg','Device is rebooting. Reopen the page after it comes back.','warn');
}catch(e){
handleAuthError(e,'rebootMsg');
setBusy('rebootBtn',false);
}
}

document.getElementById('loginBtn').addEventListener('click',login);
document.getElementById('loginPassword').addEventListener('keydown',e=>{if(e.key==='Enter')login()});
document.getElementById('logoutBtn').addEventListener('click',logout);
document.getElementById('saveWifiBtn').addEventListener('click',saveWifi);
document.getElementById('clearWifiBtn').addEventListener('click',clearWifi);
document.getElementById('saveSettingsBtn').addEventListener('click',saveSettings);
document.getElementById('saveProfileBtn').addEventListener('click',saveProfile);
document.getElementById('changePasswordBtn').addEventListener('click',changePassword);
document.getElementById('rebootBtn').addEventListener('click',rebootDevice);
if(authToken)setLoginState(true);
