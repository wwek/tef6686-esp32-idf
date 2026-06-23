// Shared Web Admin session UI. Protected nav clicks open a common login dialog.
(function(){
const TOKEN_KEY='adminToken';

let authToken=sessionStorage.getItem(TOKEN_KEY)||'';
let busy=false;
let requiresAuth=false;
let pendingHref='';
let logoutBtn=null,stateText=null;
let modal=null,modalTitle=null,modalPrompt=null,modalPasswordLabel=null,modalPassword=null,modalLoginBtn=null,modalCancelBtn=null,modalMsg=null;
let navLinks=[];
let onLoginCallback=null,onLogoutCallback=null;
let loginFailHandler=null;

function tr(key,vars){return window.I18N?I18N.t(key,vars):key}
function el(id){return document.getElementById(id)}

function isLoggedIn(){return !!authToken}
function getToken(){return authToken}

function isCurrentTarget(href){
if(!href)return true;
const target=new URL(href,window.location.href);
return target.pathname===window.location.pathname&&target.search===window.location.search;
}

function updateModalText(){
if(!modal)return;
if(modalTitle)modalTitle.textContent=tr('auth_title');
if(modalPrompt)modalPrompt.textContent=tr('auth_prompt');
if(modalPasswordLabel)modalPasswordLabel.textContent=tr('auth_password_short');
if(modalPassword)modalPassword.placeholder=tr('auth_password_short');
if(modalLoginBtn&&!busy)modalLoginBtn.textContent=tr('auth_login');
if(modalCancelBtn)modalCancelBtn.textContent=tr('auth_cancel');
}

function ensureModal(){
if(modal)return;
modal=document.createElement('div');
modal.className='auth-modal hidden';
modal.setAttribute('role','dialog');
modal.setAttribute('aria-modal','true');
modal.innerHTML=
'<div class="auth-dialog">'
+'<div class="auth-dialog-head">'
+'<div><h2 id="authModalTitle"></h2><p id="authModalPrompt" class="note"></p></div>'
+'</div>'
+'<label class="field"><span id="authModalPasswordLabel"></span><input id="authModalPassword" type="password" autocomplete="current-password"></label>'
+'<div id="authModalMsg" class="msg" aria-live="polite"></div>'
+'<div class="actions auth-dialog-actions"><button id="authModalLoginBtn"></button><button id="authModalCancelBtn" class="secondary" type="button"></button></div>'
+'</div>';
document.body.appendChild(modal);
modalTitle=el('authModalTitle');
modalPrompt=el('authModalPrompt');
modalPasswordLabel=el('authModalPasswordLabel');
modalPassword=el('authModalPassword');
modalLoginBtn=el('authModalLoginBtn');
modalCancelBtn=el('authModalCancelBtn');
modalMsg=el('authModalMsg');
modalLoginBtn.addEventListener('click',login);
modalCancelBtn.addEventListener('click',hideLogin);
modalPassword.addEventListener('keydown',e=>{
if(e.key==='Enter')login();
if(e.key==='Escape')hideLogin();
});
modal.addEventListener('click',e=>{if(e.target===modal)hideLogin()});
updateModalText();
}

function setBusy(on){
busy=on;
ensureModal();
modalLoginBtn.disabled=on;
modalLoginBtn.textContent=tr(on?'auth_logging_in':'auth_login');
modalPassword.disabled=on;
}

function showLogin(targetHref,message){
if(isLoggedIn())return;
pendingHref=targetHref||pendingHref||window.location.href;
ensureModal();
updateModalText();
if(modalMsg){
modalMsg.textContent=message||'';
modalMsg.className='msg'+(message?' warn':'');
}
modal.classList.remove('hidden');
setTimeout(()=>modalPassword.focus(),0);
}

function hideLogin(){
if(busy)return;
if(modal)modal.classList.add('hidden');
if(modalMsg){
modalMsg.textContent='';
modalMsg.className='msg';
}
}

function applyState(){
const logged=isLoggedIn();
document.querySelectorAll('.auth-bar').forEach(node=>{
node.classList.toggle('hidden',!logged);
});
if(stateText){
stateText.textContent=logged?tr('auth_logged_in'):'';
stateText.className='auth-state'+(logged?' logged-in':'');
}
if(logoutBtn)logoutBtn.classList.toggle('hidden',!logged);
document.querySelectorAll('[data-auth-gate]').forEach(node=>{
const required=node.getAttribute('data-auth-gate')==='required';
node.classList.toggle('hidden',required&&!logged);
});
document.querySelectorAll('[data-auth-login-gate]').forEach(node=>{
node.classList.toggle('hidden',logged);
});
}

async function login(){
ensureModal();
const password=modalPassword.value;
if(!password){
reportLoginFail(tr('auth_password_required'));
return;
}
setBusy(true);
try{
const r=await fetch('/api/auth/login',{
method:'POST',
headers:{'Content-Type':'application/json'},
body:JSON.stringify({password})
});
const body=await r.json().catch(()=>({}));
if(!r.ok)throw new Error(body.error||r.statusText);
authToken=body.token||'';
sessionStorage.setItem(TOKEN_KEY,authToken);
modalPassword.value='';
setBusy(false);
hideLogin();
applyState();
if(onLoginCallback)onLoginCallback(authToken);
if(pendingHref&&!isCurrentTarget(pendingHref)){
const target=pendingHref;
pendingHref='';
window.location.href=target;
return;
}
pendingHref='';
}catch(e){
setBusy(false);
reportLoginFail(e.message);
}
}

function logout(message){
authToken='';
sessionStorage.removeItem(TOKEN_KEY);
applyState();
if(onLogoutCallback)onLogoutCallback(message);
if(requiresAuth)showLogin(window.location.href,message||tr('auth_login_again'));
}

function clearSession(message){
logout(message);
}

async function apiPost(path,data,useAuth){
const headers={'Content-Type':'application/json'};
if(useAuth)headers.Authorization='Bearer '+authToken;
const r=await fetch(path,{method:'POST',headers,body:JSON.stringify(data)});
const json=await r.json().catch(()=>({}));
if(!r.ok)throw new Error(json.error||r.statusText);
return json;
}

async function apiGet(path,useAuth){
const headers={};
if(useAuth)headers.Authorization='Bearer '+authToken;
const r=await fetch(path,{method:'GET',headers});
const json=await r.json().catch(()=>({}));
if(!r.ok)throw new Error(json.error||('http_'+r.status));
return json;
}

function handleAuthError(e){
if(e&&(e.message==='auth_required'||e.message==='auth_invalid')){
clearSession(tr('auth_login_again'));
return true;
}
return false;
}

function bind(){
logoutBtn=el('authLogoutBtn');
stateText=el('authState');
navLinks=Array.from(document.querySelectorAll('a[data-auth]'));
navLinks.forEach(a=>{
a.addEventListener('click',e=>{
if(a.getAttribute('data-auth')!=='required'||isLoggedIn())return;
e.preventDefault();
showLogin(a.href);
});
});
document.querySelectorAll('[data-auth-open]').forEach(node=>{
node.addEventListener('click',()=>showLogin(window.location.href));
});
if(logoutBtn)logoutBtn.addEventListener('click',()=>logout(tr('auth_logged_out')));
if(window.I18N){
document.addEventListener('i18nchange',()=>{
updateModalText();
applyState();
});
}
}

function reportLoginFail(message){
ensureModal();
if(modalMsg){
modalMsg.textContent=message;
modalMsg.className='msg err';
}
if(loginFailHandler)loginFailHandler(message);
else if(window.console)console.warn('login failed:',message);
}

function init(options){
options=options||{};
requiresAuth=!!options.requiresAuth;
onLoginCallback=options.onLogin||null;
onLogoutCallback=options.onLogout||null;
loginFailHandler=options.onLoginFail||null;
bind();
applyState();
setTimeout(()=>{
updateModalText();
applyState();
if(requiresAuth&&!isLoggedIn())showLogin(window.location.href);
},0);
}

window.AuthBar={
init,
isLoggedIn,
getToken,
apiPost,
apiGet,
handleAuthError,
clearSession,
logout,
showLogin,
_refresh:applyState
};
})();
