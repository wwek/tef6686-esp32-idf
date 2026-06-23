// Shared header auth bar. Manages login/logout UI across pages.
// State machine: logged-out (password field + login button)
//              | logging-in (status text "logging in")
//              | logged-in  (status text + logout button)
// Persists token in sessionStorage so the three pages share a session.

(function(){
const TOKEN_KEY='adminToken';

let authToken=sessionStorage.getItem(TOKEN_KEY)||'';
let busy=false;
let passwordInput=null,loginBtn=null,logoutBtn=null,stateText=null,dividerEl=null;
let navLinks=[];
let onLoginCallback=null,onLogoutCallback=null;
let loginFailHandler=null;

function tr(key,vars){return window.I18N?I18N.t(key,vars):key}
function el(id){return document.getElementById(id)}

function isLoggedIn(){return !!authToken}
function getToken(){return authToken}

function setBusy(on){
busy=on;
if(loginBtn){
loginBtn.disabled=on;
loginBtn.textContent=tr(on?'auth_logging_in':'auth_login');
}
if(passwordInput)passwordInput.disabled=on;
}

function applyState(){
const logged=isLoggedIn();
const els=[passwordInput,loginBtn,dividerEl];
els.forEach(e=>{if(e)e.classList.toggle('hidden',logged||busy)});
const midEls=[stateText,logoutBtn];
midEls.forEach(e=>{if(e)e.classList.toggle('hidden',!logged&&!busy)});
if(stateText){
if(busy){
stateText.textContent=tr('auth_logging_in');
stateText.className='auth-state';
}else if(logged){
stateText.textContent=tr('auth_logged_in');
stateText.className='auth-state logged-in';
}else{
stateText.textContent='';
stateText.className='auth-state';
}
}
// Nav link disabled state for auth-required pages
navLinks.forEach(a=>{
const required=a.getAttribute('data-auth')==='required';
if(!required)return;
if(logged){
a.classList.remove('disabled');
a.removeAttribute('aria-disabled');
a.removeAttribute('tabindex');
}else{
a.classList.add('disabled');
a.setAttribute('aria-disabled','true');
a.setAttribute('tabindex','-1');
}
});
// Hide/show page-level auth gates
document.querySelectorAll('[data-auth-gate]').forEach(node=>{
const required=node.getAttribute('data-auth-gate')==='required';
node.classList.toggle('hidden',required&&!logged);
});
document.querySelectorAll('[data-auth-login-gate]').forEach(node=>{
node.classList.toggle('hidden',logged);
});
}

async function login(){
const password=passwordInput?passwordInput.value:'';
if(!password){
reportLoginFail(tr('auth_password_required'));
return;
}
setBusy(true);
applyState();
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
if(passwordInput)passwordInput.value='';
setBusy(false);
applyState();
if(onLoginCallback)onLoginCallback(authToken);
}catch(e){
setBusy(false);
applyState();
reportLoginFail(e.message);
}
}

function logout(message){
authToken='';
sessionStorage.removeItem(TOKEN_KEY);
applyState();
if(onLogoutCallback)onLogoutCallback(message);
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
passwordInput=el('authPassword');
loginBtn=el('authLoginBtn');
logoutBtn=el('authLogoutBtn');
stateText=el('authState');
dividerEl=el('authDivider');
navLinks=Array.from(document.querySelectorAll('a[data-auth]'));
if(loginBtn)loginBtn.addEventListener('click',login);
if(logoutBtn)logoutBtn.addEventListener('click',()=>logout(tr('auth_logged_out')));
if(passwordInput)passwordInput.addEventListener('keydown',e=>{if(e.key==='Enter')login()});
// i18n refresh
if(window.I18N){
document.addEventListener('i18nchange',()=>{applyState()});
}
}

function reportLoginFail(message){
if(loginFailHandler)loginFailHandler(message);
else if(window.console)console.warn('login failed:',message);
}

function init(options){
options=options||{};
onLoginCallback=options.onLogin||null;
onLogoutCallback=options.onLogout||null;
loginFailHandler=options.onLoginFail||null;
bind();
applyState();
// Re-apply after i18n init to make sure translated strings are correct
setTimeout(applyState,0);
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
_refresh:applyState
};
})();
