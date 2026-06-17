const LANG={
en:{title:"TEF6686 System",firmware:"Firmware",hardware:"Hardware & Runtime",wifi:"Wi-Fi",version:"Version",running:"Running",boot:"Boot",next:"Next OTA",chip_model:"Chip Model",chip_revision:"Revision",cpu_cores:"CPU Cores",flash_size:"Flash Size",psram:"PSRAM",free_heap:"Free Heap",minimum_free_heap:"Minimum Free Heap",uptime:"Uptime",wifi_mode:"Mode",wifi_connected:"Connected",wifi_ip:"IP",wifi_ap_ssid:"AP SSID",yes:"Yes",no:"No",enabled:"Enabled",disabled:"Disabled",note:"This system page is read-only. Local settings are available from the Web Admin settings page.",back_home:"Back to Tuner",settings:"Settings",lang_label:"中文"},
zh:{title:"TEF6686 系统",firmware:"固件",hardware:"硬件与运行状态",wifi:"Wi-Fi",version:"版本",running:"当前运行",boot:"启动分区",next:"下一个 OTA 槽",chip_model:"芯片型号",chip_revision:"版本修订",cpu_cores:"CPU 核心数",flash_size:"Flash 大小",psram:"PSRAM",free_heap:"当前空闲堆",minimum_free_heap:"历史最小空闲堆",uptime:"运行时长",wifi_mode:"模式",wifi_connected:"已连接",wifi_ip:"IP",wifi_ap_ssid:"AP SSID",yes:"是",no:"否",enabled:"已启用",disabled:"未启用",note:"此系统页保持只读。本地设置可在 Web Admin 设置页修改。",back_home:"返回调谐器",settings:"设置",lang_label:"EN"}
};

let curLang='en';
let currentSystemState=null;

function setText(id,value){
document.getElementById(id).textContent=value===undefined||value===null||value===''?'--':String(value);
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

function formatYesNo(value){
return value?LANG[curLang].yes:LANG[curLang].no;
}

function formatPsram(enabled,sizeBytes){
if(!enabled)return LANG[curLang].disabled;
const size=formatBytes(sizeBytes);
return size==='--'?LANG[curLang].enabled:LANG[curLang].enabled+' ('+size+')';
}

function renderSystem(data){
currentSystemState=data;
setText('version','v'+data.version+' ('+data.commit+'@'+data.branch+' '+data.date+')');
setText('running',data.running_partition||'--');
setText('boot',data.boot_partition||'--');
setText('next',data.next_partition||'--');
setText('chip_model',data.chip_model||'--');
setText('chip_revision',data.chip_revision!==undefined?String(data.chip_revision):'--');
setText('cpu_cores',data.cpu_cores!==undefined?String(data.cpu_cores):'--');
setText('flash_size',formatBytes(data.flash_size_bytes));
setText('psram',formatPsram(data.psram_enabled,data.psram_size_bytes));
setText('free_heap',formatBytes(data.free_heap_bytes));
setText('minimum_free_heap',formatBytes(data.minimum_free_heap_bytes));
setText('uptime',formatUptime(data.uptime_seconds));
setText('wifi_mode',data.wifi_mode||'--');
setText('wifi_connected',data.wifi_connected!==undefined?formatYesNo(data.wifi_connected):'--');
setText('wifi_ip',data.wifi_ip||'--');
setText('wifi_ap_ssid',data.wifi_ap_active&&data.wifi_ap_ssid?data.wifi_ap_ssid:'--');
}

function applyLang(code){
curLang=code;
const t=LANG[code]||LANG.en;
document.querySelectorAll('[data-i18n]').forEach(el=>{
const k=el.getAttribute('data-i18n');
if(t[k])el.textContent=t[k];
});
document.getElementById('langbtn').textContent=t.lang_label;
document.documentElement.lang=code==='zh'?'zh-CN':'en';
document.title=t.title;
localStorage.setItem('lang',code);
if(currentSystemState)renderSystem(currentSystemState);
}

function toggleLang(){applyLang(curLang==='en'?'zh':'en')}

async function loadSystem(){
try{
const r=await fetch('/api/system');
if(!r.ok)throw new Error(r.statusText);
const d=await r.json();
renderSystem(d);
}catch(_e){}
}

const saved=localStorage.getItem('lang');
const auto=navigator.language.startsWith('zh')?'zh':'en';
applyLang(saved||auto);
loadSystem();
