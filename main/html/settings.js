let authToken=sessionStorage.getItem('adminToken')||'';
let currentWifiState=null;
let currentAuthStatus=null;
let currentAudioEnhancerEnabled=null;
let audioEnhancerBusy=false;
let currentSystemState=null;
let loginActive=false;
const busyButtons={};

function text(id,value){const el=document.getElementById(id);if(el)el.textContent=value}
function tr(key,vars){return window.I18N?I18N.t(key,vars):key}
function msg(id,value,kind){
const el=document.getElementById(id);
if(!el)return;
el.textContent=value||'';
el.className='msg'+(kind?' '+kind:'');
}
function setBusy(id,on,busyKey){
const btn=document.getElementById(id);
if(!btn)return;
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
function clearMessages(){
['loginMsg','profileMsg','tefConfigMsg','audioProcessingMsg','wifiMsg','passwordMsg','tunerMsg'].forEach(id=>msg(id,''));
}
function renderLoginState(){
document.getElementById('loginBox').classList.toggle('hidden',loginActive);
document.getElementById('settingsBox').classList.toggle('hidden',!loginActive);
text('adminSummary',tr(loginActive?'settings_admin_active':'settings_admin'));
}
function setLoginState(on,load){
loginActive=on;
renderLoginState();
if(on&&load){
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
clearAuthSession(tr('settings_logged_out'));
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
if(e.message==='auth_required')clearAuthSession(tr('settings_login_again'));
}
function readNumber(id,label){
const el=document.getElementById(id);
const raw=el.value.trim();
if(raw==='')throw new Error(tr('settings_required',{label}));
const value=Number(raw);
if(!Number.isFinite(value))throw new Error(tr('settings_must_number',{label}));
return value;
}
async function login(){
const password=document.getElementById('loginPassword').value;
setBusy('loginBtn',true,'settings_logging_in');
try{
const d=await apiPost('/api/auth/login',{password},false);
authToken=d.token||'';
sessionStorage.setItem('adminToken',authToken);
document.getElementById('loginPassword').value='';
msg('loginMsg','');
setLoginState(true,true);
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
function renderAudioEnhancer(){
const known=currentAudioEnhancerEnabled!==null;
text('audioEnhancerState',known?tr(currentAudioEnhancerEnabled?'enabled':'disabled'):'--');
const toggle=document.getElementById('audioEnhancerToggle');
toggle.checked=!!currentAudioEnhancerEnabled;
toggle.disabled=!known||audioEnhancerBusy;
}
function formatTefXtal(type,name,hz){
const labels={0:'4 MHz',1:'9.216 MHz',2:'12 MHz',3:'55 MHz'};
const label=labels[type]||(hz?String(Number(hz)/1000000).replace(/\.?0+$/,'')+' MHz':(name||'--'));
return type===undefined||type===null?'--':label+' ('+String(type)+')';
}
function renderTefConfig(){
if(!currentSystemState){
text('tefXtalState','--');
return;
}
const active=currentSystemState.tef_xtal_type;
const next=currentSystemState.tef_xtal_saved_type;
document.getElementById('setTefXtal').value=String(next??active??0);
const activeText=formatTefXtal(active,currentSystemState.tef_xtal_name,currentSystemState.tef_xtal_hz);
const nextText=formatTefXtal(next,currentSystemState.tef_xtal_saved_name,0);
text('tefXtalState',next!==undefined&&next!==active?activeText+' -> '+nextText:activeText);
}
async function loadSettings(){
try{
const r=await fetch('/api/settings');
if(r.ok)fillSettings(await r.json());
const s=await fetch('/api/system',{headers:{Authorization:'Bearer '+authToken}});
if(s.ok){
const sys=await s.json();
currentSystemState=sys;
if(sys.audio_profile)document.getElementById('setInputProfile').value=sys.audio_profile;
if(sys.audio_enhancer_enabled!==undefined){
currentAudioEnhancerEnabled=!!sys.audio_enhancer_enabled;
renderAudioEnhancer();
}
renderTefConfig();
}
}catch(_e){}
}
async function loadWifi(){
try{
const r=await fetch('/api/wifi');
if(!r.ok)return;
const d=await r.json();
currentWifiState=d;
renderWifiState();
}catch(_e){}
}
async function loadAuthStatus(){
try{
const r=await fetch('/api/auth/status');
if(!r.ok)return;
const d=await r.json();
currentAuthStatus=d;
renderAuthStatus();
}catch(_e){}
}
function renderWifiState(){
if(!currentWifiState)return;
const d=currentWifiState;
const state=(d.mode||'--')+' '+tr(d.connected?'settings_wifi_connected':'settings_wifi_not_connected')+' '+(d.ip||d.ap_ssid||'');
text('wifiState',state.trim());
}
function renderAuthStatus(){
if(!currentAuthStatus)return;
const d=currentAuthStatus;
text('adminPasswordState',tr(d.default_password_active?'settings_default_password_active':'settings_user_password_active'));
text('sessionState',tr(d.default_password_active?'settings_logged_in_default':'settings_logged_in'));
}
async function saveWifi(){
const ssid=document.getElementById('wifiSsid').value.trim();
const password=document.getElementById('wifiPassword').value;
if(!ssid){msg('wifiMsg',tr('settings_wifi_ssid_required'),'err');return}
setBusy('saveWifiBtn',true,'settings_saving');
msg('wifiMsg',tr('settings_validating_wifi'),'warn');
try{
const d=await apiPost('/api/wifi',{ssid,password},true);
const nextIp=d.ip||'';
msg('wifiMsg',nextIp?tr('settings_wifi_saved_reopen',{ip:nextIp}):tr('settings_wifi_saved'),'ok');
document.getElementById('wifiPassword').value='';
loadWifi();
}catch(e){
handleAuthError(e,'wifiMsg');
}finally{
setBusy('saveWifiBtn',false);
}
}
async function clearWifi(){
setBusy('clearWifiBtn',true,'settings_clearing');
try{
await apiPost('/api/wifi',{clear:true},true);
document.getElementById('wifiSsid').value='';
document.getElementById('wifiPassword').value='';
msg('wifiMsg',tr('settings_wifi_cleared'),'ok');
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
volume:readNumber('setVolume',tr('settings_volume')),
muted:document.getElementById('setMuted').checked,
deemphasis_us:readNumber('setDeemphasis',tr('settings_deemphasis')),
fm_bandwidth_khz:readNumber('setFmBw',tr('settings_fm_bandwidth')),
am_bandwidth_khz:readNumber('setAmBw',tr('settings_am_bandwidth')),
agc_index:readNumber('setAgc',tr('settings_agc')),
antenna_index:readNumber('setAntenna',tr('settings_antenna')),
audio_mode:readNumber('setAudioMode',tr('settings_audio_mode')),
squelch_threshold_db:readNumber('setSquelch',tr('settings_squelch')),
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
setBusy('saveSettingsBtn',true,'settings_saving');
try{
const d=await apiPost('/api/settings',data,true);
fillSettings(d);
msg('tunerMsg',tr('settings_tuner_saved'),'ok');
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
msg('passwordMsg',tr('settings_password_length'),'err');
return;
}
if(newPassword!==confirmPassword){
msg('passwordMsg',tr('settings_password_mismatch'),'err');
return;
}
setBusy('changePasswordBtn',true,'settings_changing');
try{
await apiPost('/api/auth/password',{new_password:newPassword},true);
document.getElementById('newPassword').value='';
document.getElementById('confirmPassword').value='';
currentAuthStatus={default_password_active:false};
renderAuthStatus();
clearAuthSession(tr('settings_password_changed'));
}catch(e){
handleAuthError(e,'passwordMsg');
}finally{
setBusy('changePasswordBtn',false);
}
}
async function saveProfile(){
const profile=document.getElementById('setInputProfile').value;
const data=profile==='default'?{clear:true}:{profile};
setBusy('saveProfileBtn',true,'settings_saving');
try{
await apiPost('/api/audio-profile',data,true);
msg('profileMsg',tr('settings_profile_saved'),'ok');
}catch(e){
handleAuthError(e,'profileMsg');
}finally{
setBusy('saveProfileBtn',false);
}
}
async function saveTefConfig(){
const xtalType=Number(document.getElementById('setTefXtal').value);
setBusy('saveTefConfigBtn',true,'settings_saving');
try{
const d=await apiPost('/api/tef-config',{xtal_type:xtalType},true);
currentSystemState=Object.assign({},currentSystemState||{},d);
renderTefConfig();
msg('tefConfigMsg',tr(d.reboot_required?'settings_tef_config_saved':'settings_tef_config_saved_active'),'ok');
}catch(e){
handleAuthError(e,'tefConfigMsg');
}finally{
setBusy('saveTefConfigBtn',false);
}
}
async function setAudioEnhancerEnabled(enabled){
if(currentAudioEnhancerEnabled===null)return;
audioEnhancerBusy=true;
renderAudioEnhancer();
msg('audioProcessingMsg',tr('settings_audio_enhancer_saving'),'warn');
try{
const d=await apiPost('/api/audio-enhancer',{enabled},true);
currentAudioEnhancerEnabled=!!d.audio_enhancer_enabled;
renderAudioEnhancer();
msg('audioProcessingMsg',tr('settings_audio_enhancer_saved'),'ok');
}catch(e){
renderAudioEnhancer();
handleAuthError(e,'audioProcessingMsg');
}finally{
audioEnhancerBusy=false;
renderAudioEnhancer();
}
}
document.getElementById('loginBtn').addEventListener('click',login);
document.getElementById('loginPassword').addEventListener('keydown',e=>{if(e.key==='Enter')login()});
document.getElementById('logoutBtn').addEventListener('click',logout);
document.getElementById('saveWifiBtn').addEventListener('click',saveWifi);
document.getElementById('clearWifiBtn').addEventListener('click',clearWifi);
document.getElementById('saveSettingsBtn').addEventListener('click',saveSettings);
document.getElementById('saveProfileBtn').addEventListener('click',saveProfile);
document.getElementById('saveTefConfigBtn').addEventListener('click',saveTefConfig);
document.getElementById('audioEnhancerToggle').addEventListener('change',e=>setAudioEnhancerEnabled(e.target.checked));
document.getElementById('changePasswordBtn').addEventListener('click',changePassword);
if(window.I18N){
I18N.init('settings_title');
document.addEventListener('i18nchange',()=>{
renderLoginState();
renderWifiState();
renderAuthStatus();
renderTefConfig();
renderAudioEnhancer();
renderBusyButtons();
});
}
if(authToken)setLoginState(true,true);
