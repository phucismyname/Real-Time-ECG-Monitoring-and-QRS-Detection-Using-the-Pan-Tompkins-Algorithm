'use strict';
// ECG Studio: browser-side DSP and CSV capture; no external libraries.
const $ = (id) => document.getElementById(id);
const MAX_RECORD = 100000;
const MAX_DISPLAY = 8000;
const rawHistory = [[],[],[]];
const filteredHistory = [[],[],[]];
let fs = 0, received = 0, lastPacketTime = 0, ws = null, reconnectTimer = null;
let recording = false, capture = [], captureFs = 0, captureStartedAt = '', capturedIndex = 0;
let lcdSnapshot = null, lcdPacketTime = 0;
let filterChain = [[],[],[]], view = 'lcd', renderedVersion = 0;
const canvases=[0,1,2].map(ch=>$('ecgCanvas'+ch));
function clearLeadMetrics(){for(let ch=0;ch<3;ch++)for(const key of ['bpmValue','rrValue','mvValue'])$(key+ch).textContent='—';}
function resetStream(){lcdSnapshot=null;lcdPacketTime=0;for(let ch=0;ch<3;ch++){rawHistory[ch].length=0;filteredHistory[ch].length=0;filterChain[ch]=buildFilters(fs);$('plotEmpty'+ch).hidden=false;}clearLeadMetrics();}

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
function processSample(x,ch) { let y=x; for(const b of filterChain[ch]) y=b.process(y); return y; }
function refreshProcessing() {
  for(let ch=0;ch<3;ch++){
    filterChain[ch]=buildFilters(fs);filteredHistory[ch].length=0;
    for(const x of rawHistory[ch])filteredHistory[ch].push(processSample(x,ch));
  }
  updateMetrics();requestDraw();
}
function addSample(frame) {
  const filtered=frame.map((x,ch)=>processSample(x,ch));
  for(let ch=0;ch<3;ch++){
    rawHistory[ch].push(frame[ch]);filteredHistory[ch].push(filtered[ch]);
  }
  received++;
  if(recording){
    const idx=capturedIndex++;
    capture.push([idx,idx/captureFs,...frame,...filtered]);
    if(capture.length>=MAX_RECORD)stopRecording('Đạt giới hạn 100.000 mẫu');
  }
}
function setConnection(status) {
  $('conn').className='connection '+(status==='connected'?'online':'offline');
  $('connText').textContent=status==='connected'?'Đã kết nối':status==='connecting'?'Đang kết nối':'Mất kết nối';
  if(status!=='connected') { $('streamState').textContent='Không có luồng'; clearLeadMetrics(); }
}
function connect() {
  setConnection('connecting');
  const scheme=location.protocol==='https:'?'wss':'ws';
  const socket=new WebSocket(`${scheme}://${location.host}/ws`);
  ws=socket;
  socket.onopen=()=>{if(ws!==socket)return;lastPacketTime=0;resetStream();requestDraw();setConnection('connected');$('streamState').textContent='Chờ mẫu mới';};
  socket.onmessage=(ev)=>{
    if(ws!==socket)return;
    let p;try{p=JSON.parse(ev.data);}catch(e){return;}
    if(p.type==='lcd'){receiveDisplay(p);return;}
    if(p.type!=='ecg'||p.unit!=='mV'||!Array.isArray(p.leads)||p.leads.length!==3)return;
    const rate=Number(p.fs),names=['I','II','III'];
    if(![200,400,800].includes(rate))return;
    const count=p.leads[0]?.samples?.length;
    if(!Number.isInteger(count)||count<1||count>10)return;
    if(!p.leads.every((lead,ch)=>lead.name===names[ch]&&Array.isArray(lead.samples)&&lead.samples.length===count&&lead.samples.every(Number.isFinite)))return;
    if(fs!==rate){if(recording)stopRecording('Tần số lấy mẫu thay đổi');fs=rate;resetStream();}
    for(let i=0;i<count;i++)addSample(p.leads.map(lead=>lead.samples[i]));
    // Trim once per packet, rather than shifting six arrays for every sample.
    for(let ch=0;ch<3;ch++){
      const excess=rawHistory[ch].length-MAX_DISPLAY;
      if(excess>0){rawHistory[ch].splice(0,excess);filteredHistory[ch].splice(0,excess);}
      const lead=p.leads[ch];
      if(view==='lcd')continue;
      $('bpmValue'+ch).textContent=Number.isFinite(lead.bpm)&&lead.bpm>0?lead.bpm:'—';
      $('rrValue'+ch).textContent=Number.isFinite(lead.rr_ms)&&lead.rr_ms>0?lead.rr_ms:'—';
      $('plotEmpty'+ch).hidden=true;
    }
    lastPacketTime=Date.now();
    $('fsValue').textContent=String(fs);
    $('streamState').textContent='Đang nhận I · II · III';
    requestDraw();
  };
  socket.onerror=()=>socket.close();
  socket.onclose=()=>{if(ws!==socket)return;lcdSnapshot=null;lcdPacketTime=0;requestDraw();if(recording)stopRecording('Mất kết nối');setConnection('disconnected');clearTimeout(reconnectTimer);reconnectTimer=setTimeout(connect,2000);};
}
function updateMetrics(){
  $('receivedValue').textContent=received.toLocaleString('vi-VN');
  const count=Math.min(rawHistory[0].length,Math.max(2,Math.round(($('windowSec').valueAsNumber||Number($('windowSec').value))*fs)));
  const data=(view==='filtered'?filteredHistory[0]:rawHistory[0]).slice(-count);
  if(data.length>1) {let min=Infinity,max=-Infinity;for(const x of data){if(x<min)min=x;if(x>max)max=x;}$('ppValue').textContent=(max-min).toFixed(3);} else $('ppValue').textContent='—';
  for(let ch=0;ch<3;ch++){const data=view==='filtered'?filteredHistory[ch]:rawHistory[ch];$('mvValue'+ch).textContent=data.length&&Date.now()-lastPacketTime<2500?data[data.length-1].toFixed(3):'—';}
  if(view==='lcd')updateDisplayMetrics();
  $('recordCount').textContent=capture.length.toLocaleString('vi-VN')+' mẫu đã ghi';
  const seconds=captureFs?capture.length/captureFs:0;
  $('durationValue').textContent=`${String(Math.floor(seconds/60)).padStart(2,'0')}:${String(Math.floor(seconds%60)).padStart(2,'0')}`;
  $('exportBtn').disabled=capture.length===0;
  $('clearBtn').disabled=recording||capture.length===0;
}
function requestDraw(){ if(renderedVersion)return; renderedVersion=requestAnimationFrame(()=>{renderedVersion=0;updateMetrics();draw();}); }
function draw(){for(let ch=0;ch<3;ch++)drawLead(ch);}
function drawLead(ch) {
  if(view==='lcd'){drawDisplay(ch);return;}
  const canvas=canvases[ch],ctx=canvas.getContext('2d');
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
  const all=view==='filtered'?filteredHistory[ch]:rawHistory[ch];
  const values=all.slice(-visible);
  let min=-5,max=5;
  if(values.length){if($('autoScale').checked){min=Infinity;max=-Infinity;for(const x of values){if(x<min)min=x;if(x>max)max=x;}let pad=Math.max((max-min)*.15,.05);min-=pad;max+=pad;}}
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
  ctx.beginPath();ctx.lineWidth=1.8;ctx.strokeStyle=['#56edc6','#74aef8','#ffbf69'][ch];ctx.lineJoin='round';
  const denom=Math.max(1,visible-1),range=Math.max(1e-10,max-min);
  for(let i=0;i<values.length;i++){
    const x=left+plotW*(denom-(values.length-1-i))/denom;
    const y=top+(max-values[i])/range*plotH;
    if(i===0)ctx.moveTo(x,y);else ctx.lineTo(x,y);
  }ctx.stroke();ctx.restore();
}
function setView(next){view=next;for(const id of ['windowSec','autoScale'])$(id).disabled=view==='lcd';$('showLcd').classList.toggle('selected',view==='lcd');$('showFiltered').classList.toggle('selected',view==='filtered');$('showRaw').classList.toggle('selected',view==='raw');$('signalLabel').textContent=view==='lcd'?'ECG theo màn hình LCD':view==='filtered'?'ECG đã lọc':'ECG gốc';updateMetrics();requestDraw();}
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
  const lines=['sample_index,time_s,I_raw_mV,II_raw_mV,III_raw_mV,I_filtered_mV,II_filtered_mV,III_filtered_mV'];
  for(const row of capture) lines.push(row.map((v,i)=>i?v.toFixed(6):v).join(','));
  const blob=new Blob(['\ufeff'+lines.join('\r\n')+'\r\n'],{type:'text/csv;charset=utf-8'});
  const url=URL.createObjectURL(blob);const a=document.createElement('a');a.href=url;a.download='ADS1293_ECG_'+captureStartedAt.replace(/[:.]/g,'-')+'.csv';document.body.appendChild(a);a.click();a.remove();setTimeout(()=>URL.revokeObjectURL(url),1000);
}
$('showLcd').addEventListener('click',()=>setView('lcd'));
$('showFiltered').addEventListener('click',()=>setView('filtered'));
$('showRaw').addEventListener('click',()=>setView('raw'));
for(const id of ['filterEnable','hpValue','lpValue','notchValue']) $(id).addEventListener('change',refreshProcessing);
$('windowSec').addEventListener('change',()=>{$('windowLabel').textContent='Cửa sổ '+$('windowSec').value+' giây';updateMetrics();requestDraw();});
$('autoScale').addEventListener('change',requestDraw);
$('recordBtn').addEventListener('click',toggleRecording);
$('exportBtn').addEventListener('click',exportCsv);
$('clearBtn').addEventListener('click',()=>{if(recording)return;if(confirm('Xóa bản ghi ECG trong bộ nhớ trình duyệt?')){capture=[];capturedIndex=0;captureFs=0;captureStartedAt='';$('recStatus').textContent='IDLE';$('recordLabel').textContent='Chưa ghi dữ liệu';updateMetrics();}});
window.addEventListener('resize',requestDraw);
setInterval(()=>{if(lastPacketTime){$('lastPacket').textContent='Gói cuối: '+Math.round((Date.now()-lastPacketTime)/1000)+'s trước';if(Date.now()-lastPacketTime>2500){$('streamState').textContent='Tạm ngừng dữ liệu';clearLeadMetrics();}}},1000);
updateMetrics();requestDraw();connect();

// Render the LCD snapshot directly: no second filter or resampling in this view.
function receiveDisplay(p){
  if(![200,400,800].includes(p.fs)||![0,1,2].includes(p.speed)||!Number.isInteger(p.inverted_mask)||!Number.isFinite(p.scale_mv)||p.scale_mv<0)return;
  if(!Array.isArray(p.leads)||p.leads.length!==3)return;
  const count=p.leads[0]?.samples?.length;
  if(!Number.isInteger(count)||count>276||!p.leads.every(l=>Array.isArray(l.samples)&&l.samples.length===count&&l.samples.every(Number.isFinite)&&Number.isFinite(l.millivolts)))return;
  lcdSnapshot=p;lcdPacketTime=Date.now();requestDraw();
}
function updateDisplayMetrics(){
  const p=lcdSnapshot,live=p&&Date.now()-lcdPacketTime<2500;
  for(let ch=0;ch<3;ch++){
    const l=live?p.leads[ch]:null,valid=l&&p.signal_present&&l.enabled;
    $('plotEmpty'+ch).hidden=!!(valid&&l.samples.length>1);
    $('bpmValue'+ch).textContent=valid&&l.valid?l.bpm:'—';
    $('rrValue'+ch).textContent=valid&&l.valid?l.rr_ms:'—';
    $('mvValue'+ch).textContent=valid?((p.inverted_mask&(1<<ch)?-1:1)*l.millivolts).toFixed(3):'—';
  }
  $('ppValue').textContent=live&&p.signal_present&&p.leads[0].enabled&&p.leads[0].samples.length?(Math.max(...p.leads[0].samples)-Math.min(...p.leads[0].samples)).toFixed(3):'—';
  $('windowLabel').textContent=live?'LCD · '+(p.speed===0?'0.5':p.speed===2?'2':'1')+'X · '+(p.filter_on?'Lọc bật':'Lọc tắt'):'Chờ màn hình LCD';
  if(live){$('fsValue').textContent=String(p.fs);$('streamState').textContent=p.frozen?'Dừng hình / HOLD':p.signal_present?'Theo màn hình LCD':'Chờ tín hiệu LCD';}
}
function drawDisplay(ch){
  const canvas=canvases[ch],ctx=canvas.getContext('2d'),rect=canvas.getBoundingClientRect();
  if(rect.width<2||rect.height<2)return;
  const dpr=Math.min(window.devicePixelRatio||1,2),w=rect.width,h=rect.height;
  canvas.width=Math.round(w*dpr);canvas.height=Math.round(h*dpr);ctx.setTransform(dpr,0,0,dpr,0,0);ctx.clearRect(0,0,w,h);
  const left=51,top=27,pw=w-left-14,ph=h-top-28;
  if(pw<=0||ph<=0)return;
  ctx.strokeStyle='#1c3345';ctx.lineWidth=1;
  for(let i=0;i<=14;i++){const x=left+pw*i/14;ctx.beginPath();ctx.moveTo(x,top);ctx.lineTo(x,top+ph);ctx.stroke();}
  for(let i=0;i<=4;i++){const y=top+ph*i/4;ctx.beginPath();ctx.moveTo(left,y);ctx.lineTo(left+pw,y);ctx.stroke();}
  const p=lcdSnapshot,l=p?.leads[ch];
  if(!p||Date.now()-lcdPacketTime>=2500||!p.signal_present||!l.enabled||l.samples.length<2)return;
  const values=l.samples,min=Math.min(...values),max=Math.max(...values);
  const mid=p.scale_mv>0?0:(min+max)/2,span=p.scale_mv>0?2*p.scale_mv:Math.max(max-min,.00001)*1.25;
  const polarity=p.inverted_mask&(1<<ch)?-1:1;
  ctx.fillStyle='#7791a7';ctx.font='10px monospace';ctx.textAlign='right';
  for(let i=0;i<=4;i++)ctx.fillText((polarity*mid+span*(.5-i/4)).toFixed(3),left-8,top+ph*i/4+4);
  ctx.beginPath();ctx.strokeStyle=['#56edc6','#74aef8','#ffbf69'][ch];ctx.lineWidth=1.8;
  for(let i=0;i<values.length;i++){
    const x=left+pw*(276-values.length+i)/275;
    const y=Math.max(top+2,Math.min(top+ph-3,top+ph/2-polarity*(values[i]-mid)/span*(ph-6)));
    if(i===0)ctx.moveTo(x,y);else ctx.lineTo(x,y);
    if(l.peaks?.[i]){ctx.moveTo(x-4,Math.max(top+2,y-4));ctx.lineTo(x+4,Math.min(top+ph-3,y+4));ctx.moveTo(x-4,Math.min(top+ph-3,y+4));ctx.lineTo(x+4,Math.max(top+2,y-4));ctx.moveTo(x,y);}
  }
  ctx.stroke();
}
setInterval(()=>{if(view==='lcd')requestDraw();},1000);

setView('lcd');
