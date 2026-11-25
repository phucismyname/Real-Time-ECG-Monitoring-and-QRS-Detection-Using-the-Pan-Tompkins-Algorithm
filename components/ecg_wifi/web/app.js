'use strict';
// ECG Studio: browser-side DSP and CSV capture; no external libraries.
const $ = (id) => document.getElementById(id);
const MAX_RECORD = 100000;
const MAX_DISPLAY = 2200;
const rawHistory = [];
const filteredHistory = [];
let fs = 0, received = 0, lastPacketTime = 0, ws = null, reconnectTimer = null;
let recording = false, capture = [], captureFs = 0, captureStartedAt = '', capturedIndex = 0;
let filterChain = [], view = 'filtered', renderedVersion = 0;
const canvas = $('ecgCanvas');
const ctx = canvas.getContext('2d');

function biquad(kind, f0, sampleRate, q = Math.SQRT1_2) {
  const w = 2 * Math.PI * f0 / sampleRate;
  const c = Math.cos(w), s = Math.sin(w), a = s / (2 * q);
  let b0, b1, b2;
  if (kind === 'hp') { b0 = (1+c)/2; b1 = -(1+c); b2 = b0; }
  else if (kind === 'lp') { b0 = (1-c)/2; b1 = 1-c; b2 = b0; }
  else { b0 = 1; b1 = -2*c; b2 = 1; }
  const a0 = 1+a, a1=-2*c, a2=1-a;
  let z1=0,z2=0;
  b0/=a0; b1/=a0; b2/=a0;
  return {process(x) {
    const y = b0*x+z1;
    z1 = b1*x - (a1/a0)*y+z2;
    z2 = b2*x - (a2/a0)*y;
    return y;
  }};
}
function buildFilters(rate) {
  if (!rate || !$('filterEnable').checked) return [];
  const filters = [];
  const hp = Number($('hpValue').value), lp=Number($('lpValue').value), notch=Number($('notchValue').value);
  if (hp && hp < rate/2) filters.push(biquad('hp',hp,rate));
  if (lp && lp < rate/2) filters.push(biquad('lp',lp,rate));
  // High-Q notch attenuates a narrow frequency range near 50/60 Hz.
  if (notch && notch < rate/2) filters.push(biquad('notch',notch,rate,15));
  return filters;
}
function processSample(x) { let y=x; for(const b of filterChain) y=b.process(y); return y; }
function refreshProcessing() {
  filterChain=buildFilters(fs);
  filteredHistory.length=0;
  for(const x of rawHistory) filteredHistory.push(processSample(x));
  updateMetrics(); requestDraw();
}
function addSample(x) {
  if(!Number.isFinite(x)) return;
  rawHistory.push(x);
  const filtered=processSample(x);
  filteredHistory.push(filtered);
  if(rawHistory.length>MAX_DISPLAY) {rawHistory.shift();filteredHistory.shift();}
  received++;
  if(recording) {
    if(capture.length>=MAX_RECORD){stopRecording('Đạt giới hạn 100.000 mẫu');return;}
    const idx=capturedIndex++;
    capture.push([idx,idx / captureFs,x,filtered]);
    if(capture.length>=MAX_RECORD) stopRecording('Đạt giới hạn 100.000 mẫu');
  }
}
function setConnection(status) {
  $('conn').className='connection '+(status==='connected'?'online':'offline');
  $('connText').textContent=status==='connected'?'Đã kết nối':status==='connecting'?'Đang kết nối':'Mất kết nối';
  if(status!=='connected') { $('streamState').textContent='Không có luồng'; $('bpmValue').textContent=$('rrValue').textContent='—'; }
}
function connect() {
  setConnection('connecting');
  const scheme=location.protocol==='https:'?'wss':'ws';
  const socket=new WebSocket(`${scheme}://${location.host}/ws`);
  ws=socket;
  socket.onopen=()=>{if(ws!==socket)return;setConnection('connected');$('streamState').textContent='Chờ mẫu mới';};
  socket.onmessage=(ev)=>{
    if(ws!==socket)return;
    let p;try{p=JSON.parse(ev.data);}catch(e){return;}
    if(p.type!=='ecg'||!Array.isArray(p.samples))return;
    const rate=Number(p.fs);
    if(!Number.isFinite(rate)||rate<=0||rate>10000)return;
    // A different sampling rate invalidates DSP state and time axis.
    if(fs!==rate){fs=rate;rawHistory.length=0;filteredHistory.length=0;filterChain=buildFilters(fs);if(recording)stopRecording('Tần số lấy mẫu thay đổi');}
    for(const val of p.samples){const x=Number(val);if(Number.isFinite(x))addSample(x);}
    $('bpmValue').textContent=Number.isFinite(p.bpm)&&p.bpm>0?String(p.bpm):'—';
    $('rrValue').textContent=Number.isFinite(p.rr_ms)&&p.rr_ms>0?String(p.rr_ms):'—';
    lastPacketTime=Date.now();
    $('plotEmpty').hidden=rawHistory.length>0;
    $('fsValue').textContent=String(fs);
    $('streamState').textContent=p.simulated?'Dữ liệu mô phỏng':'Đang nhận ADC';
    updateMetrics();requestDraw();
  };
  socket.onerror=()=>socket.close();
  socket.onclose=()=>{if(ws!==socket)return;setConnection('disconnected');clearTimeout(reconnectTimer);reconnectTimer=setTimeout(connect,2000);};
}
function updateMetrics(){
  $('receivedValue').textContent=received.toLocaleString('vi-VN');
  const count=Math.min(rawHistory.length,Math.max(2,Math.round(($('windowSec').valueAsNumber||Number($('windowSec').value))*fs)));
  const data=(view==='filtered'?filteredHistory:rawHistory).slice(-count);
  if(data.length>1) {let min=Infinity,max=-Infinity;for(const x of data){if(x<min)min=x;if(x>max)max=x;}$('ppValue').textContent=(max-min).toFixed(3);} else $('ppValue').textContent='—';
  $('recordCount').textContent=capture.length.toLocaleString('vi-VN')+' mẫu đã ghi';
  const seconds=captureFs?capture.length/captureFs:0;
  $('durationValue').textContent=`${String(Math.floor(seconds/60)).padStart(2,'0')}:${String(Math.floor(seconds%60)).padStart(2,'0')}`;
  $('exportBtn').disabled=capture.length===0;
  $('clearBtn').disabled=recording||capture.length===0;
}
function requestDraw(){ if(renderedVersion)return; renderedVersion=requestAnimationFrame(()=>{renderedVersion=0;draw();}); }
function draw() {
  const rect=canvas.getBoundingClientRect();
  if(rect.width<2||rect.height<2)return;
  const dpr=Math.min(window.devicePixelRatio||1,2);
  const w=rect.width,h=rect.height;
  const pw=Math.round(w*dpr),ph=Math.round(h*dpr);
  if(canvas.width!==pw||canvas.height!==ph){canvas.width=pw;canvas.height=ph;}
  ctx.setTransform(dpr,0,0,dpr,0,0);
  ctx.clearRect(0,0,w,h);
  const left=51,right=14,top=27,bottom=28,plotW=w-left-right,plotH=h-top-bottom;
  if(plotW<=0||plotH<=0)return;
  const duration=Number($('windowSec').value), visible=Math.max(2,Math.round(duration*(fs||200)));
  const all=view==='filtered'?filteredHistory:rawHistory;
  const values=all.slice(-visible);
  let min=-1,max=1;
  if(values.length){if($('autoScale').checked){min=Infinity;max=-Infinity;for(const x of values){if(x<min)min=x;if(x>max)max=x;}let pad=Math.max((max-min)*.15,.0005);min-=pad;max+=pad;}}
  // Draw muted grid with stronger 1-second lines.
  ctx.lineWidth=1;ctx.strokeStyle='#1c3345';
  for(let i=0;i<=5;i++){const y=top+plotH*i/5;ctx.beginPath();ctx.moveTo(left,y);ctx.lineTo(left+plotW,y);ctx.stroke();}
  const gridSeconds=Math.max(1,Math.ceil(duration));
  for(let s=0;s<=gridSeconds;s++){const x=left+plotW*s/duration;if(x>left+plotW+.5)break;ctx.strokeStyle='#2b4b59';ctx.beginPath();ctx.moveTo(x,top);ctx.lineTo(x,top+plotH);ctx.stroke();}
  ctx.fillStyle='#7791a7';ctx.font='10px ui-monospace,Consolas,monospace';ctx.textAlign='right';
  for(let i=0;i<=4;i++){const value=max-(max-min)*i/4;ctx.fillText(value.toFixed(2),left-8,top+plotH*i/4+4);}
  ctx.textAlign='center';for(let s=0;s<=duration;s++){ctx.fillText(`${s-duration}s`,left+plotW*s/duration,top+plotH+18);}
  if(values.length<2)return;
  ctx.save();ctx.beginPath();ctx.rect(left,top,plotW,plotH);ctx.clip();
  ctx.beginPath();ctx.lineWidth=1.8;ctx.strokeStyle=view==='filtered'?'#56edc6':'#74aef8';ctx.lineJoin='round';
  const denom=Math.max(1,visible-1),range=Math.max(1e-10,max-min);
  for(let i=0;i<values.length;i++){
    const x=left+plotW*(denom-(values.length-1-i))/denom;
    const y=top+(max-values[i])/range*plotH;
    if(i===0)ctx.moveTo(x,y);else ctx.lineTo(x,y);
  }ctx.stroke();ctx.restore();
}
function setView(next){view=next;$('showFiltered').classList.toggle('selected',view==='filtered');$('showRaw').classList.toggle('selected',view==='raw');$('signalLabel').textContent=view==='filtered'?'ECG đã lọc':'ECG gốc';updateMetrics();requestDraw();}
function stopRecording(message){recording=false;$('recordBtn').classList.remove('recording');$('recordBtn').innerHTML='<span class="rec-dot"></span> Bắt đầu ghi';$('recStatus').textContent='SAVED';$('recStatus').classList.remove('active');$('recordLight').classList.remove('active');$('recordLabel').textContent=message||'Đã dừng ghi';updateMetrics();}
function toggleRecording(){
  if(recording){stopRecording('Đã dừng ghi');return;}
  if(!fs||!lastPacketTime||Date.now()-lastPacketTime>3000){alert('Chưa nhận được mẫu ECG mới từ ADS1293.');return;}
  // Deliberately starts a new recording; previous capture may be exported first.
  if(capture.length && !confirm('Bắt đầu ghi mới sẽ thay thế bản ghi trong bộ nhớ. Bạn đã xuất CSV cũ chưa?'))return;
  capture=[];capturedIndex=0;captureFs=fs;captureStartedAt=new Date().toISOString();recording=true;
  $('recordBtn').classList.add('recording');$('recordBtn').innerHTML='<span class="rec-dot"></span> Dừng ghi';$('recStatus').textContent='REC';$('recStatus').classList.add('active');$('recordLight').classList.add('active');$('recordLabel').textContent='Đang ghi dữ liệu';updateMetrics();
}
function exportCsv(){
  if(!capture.length)return;
  // UTF-8 BOM helps Excel recognize Vietnamese and spreadsheet apps recognize UTF-8.
  const lines=['sample_index,time_s,raw_normalized,filtered_normalized'];
  for(const row of capture) lines.push(`${row[0]},${row[1].toFixed(6)},${row[2].toFixed(7)},${row[3].toFixed(7)}`);
  const blob=new Blob(['\ufeff'+lines.join('\r\n')+'\r\n'],{type:'text/csv;charset=utf-8'});
  const url=URL.createObjectURL(blob);const a=document.createElement('a');a.href=url;a.download='ADS1293_ECG_'+captureStartedAt.replace(/[:.]/g,'-')+'.csv';document.body.appendChild(a);a.click();a.remove();setTimeout(()=>URL.revokeObjectURL(url),1000);
}
$('showFiltered').addEventListener('click',()=>setView('filtered'));
$('showRaw').addEventListener('click',()=>setView('raw'));
for(const id of ['filterEnable','hpValue','lpValue','notchValue']) $(id).addEventListener('change',refreshProcessing);
$('windowSec').addEventListener('change',()=>{$('windowLabel').textContent='Cửa sổ '+$('windowSec').value+' giây';updateMetrics();requestDraw();});
$('autoScale').addEventListener('change',requestDraw);
$('recordBtn').addEventListener('click',toggleRecording);
$('exportBtn').addEventListener('click',exportCsv);
$('clearBtn').addEventListener('click',()=>{if(recording)return;if(confirm('Xóa bản ghi ECG trong bộ nhớ trình duyệt?')){capture=[];capturedIndex=0;captureFs=0;captureStartedAt='';$('recStatus').textContent='IDLE';$('recordLabel').textContent='Chưa ghi dữ liệu';updateMetrics();}});
window.addEventListener('resize',requestDraw);
setInterval(()=>{if(lastPacketTime){$('lastPacket').textContent='Gói cuối: '+Math.round((Date.now()-lastPacketTime)/1000)+'s trước';if(Date.now()-lastPacketTime>2500){$('streamState').textContent='Tạm ngừng dữ liệu';$('bpmValue').textContent=$('rrValue').textContent='—';}}},1000);
updateMetrics();requestDraw();connect();
