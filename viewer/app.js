'use strict';
const $ = id => document.getElementById(id);
let session = null, index = 0, playing = false, lastTime = 0, elapsed = 0, source = 'synthetic', importedRows = null;
let loadSequence = 0, inputMode = 'geometry';
let calibrationOverride = null;
const labels = {ok:'Sensor ready',missing:'Sensor missing',excessive_tilt:'Tilt limit',stale_or_invalid_time:'Stale data',out_of_order:'Out of order',invalid_returns:'Invalid returns',masked_coverage:'Masked coverage',recording_gap:'Recording gap',process_restart:'Monitor restarted',source_reset:'Source reset',source_disconnected:'Source disconnected',source_error:'Source error',invalid_stream:'Corrupt sensor data'};
function playbackButton() {
  $('play').textContent = playing ? 'Ⅱ Pause' : '▶ Play';
  $('play').setAttribute('aria-label', playing ? 'Pause recording' : 'Play recording');
}
const time = n => (n / 1000).toFixed(2);
const origin = () => session.frames[0].observation.received_ms;
const duration = () => session.frames.at(-1).observation.received_ms - origin();
function indexAtTime(t) { let i=session.frames.findIndex(f=>f.observation.received_ms>=t); if(i<0)return session.frames.length-1; while(i+1<session.frames.length&&session.frames[i+1].observation.received_ms===session.frames[i].observation.received_ms)i++;return i; }
function message(text) { $('error').hidden = !text; $('error').textContent = text; }
async function load(imported = null, mode = imported ? 'import' : 'geometry') {
  const requestId = ++loadSequence;
  playing = false; playbackButton(); window.dispatchEvent(new Event('bike360:pause')); $('generate').disabled = true; document.querySelector('.scan-panel').setAttribute('aria-busy','true'); message('');
  try {
    const incomingConfig = imported && imported !== importedRows && imported.metadata?.detector_config;
    const config = incomingConfig || {...(session?.config || {}), distance_m:Number($('threshold').value)};
    const body = imported ? (Array.isArray(imported) ? {rows:imported,config} : {recording:imported,config}) : {scenario:$('scenario').value,fault:$('fault').value,corrupt:$('wireCorrupt').checked,config};
    if(calibrationOverride !== null) body.calibration = calibrationOverride;
    const alignment=imported && imported!==importedRows ? imported.metadata?.video_sync : session?.metadata.video_sync;
    if(alignment)body.video_sync=alignment;
    const endpoint = imported ? '/api/replay' : mode === 'wire' ? '/api/wire-demo' : '/api/simulate';
    const response = await fetch(endpoint, {method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(body)});
    const data = await response.json();
    if (!response.ok) throw new Error(data.error || 'Replay failed');
    if (requestId !== loadSequence) return;
    session = data; index = 0; elapsed = 0; importedRows = imported; inputMode = mode; source = imported ? 'imported' : 'synthetic';
    let latestScan=null;
    for(const frame of session.frames){if(frame.health!=='ok')latestScan=null;else if(frame.observation.type==='scan')latestScan=frame.display_observation || frame.observation;frame.displayScan=latestScan;}
    const calibration=data.calibration;
    if(calibration){
      $('mountYaw').value=calibration.yaw_deg;$('mountForward').value=calibration.sensor_forward_m;$('mountLeft').value=calibration.sensor_left_m;
      $('bodyHalfLength').value=calibration.body_half_length_m;$('bodyHalfWidth').value=calibration.body_half_width_m;$('bodyProxyEnabled').checked=calibration.body_proxy_enabled;
      $('blockedSectors').value=calibration.blocked_sectors.map(s=>s.join(':')).join(', ');
    }
    if(!Array.from($('threshold').options).some(o=>Number(o.value)===data.config.distance_m))$('threshold').add(new Option(`${data.config.distance_m} m`,data.config.distance_m));
    $('threshold').value=String(data.config.distance_m);
    $('sourceTag').replaceChildren(document.createTextNode(imported ? 'Imported recording' : mode === 'wire' ? 'Packet recording' : 'Synthetic recording'), document.createElement('br'));
    const small = document.createElement('small'); small.textContent = imported ? 'Provenance unverified' : 'Simulated data'; $('sourceTag').append(small);
    $('seek').max = session.frames.length - 1; $('seek').value = 0;
    $('candidates').textContent = data.summary.candidates; $('incomplete').textContent = data.summary.incomplete;
    $('p99').textContent = data.summary.p99_observation_age_ms == null ? '—' : data.summary.p99_observation_age_ms.toFixed(0);
    $('provenance').textContent = `Source: ${data.metadata.provenance}. Timing: ${data.metadata.timing_basis || 'unverified'}. ${data.metadata.orientation || ''}${data.metadata.decoder ? ' · CRC errors: '+data.metadata.decoder.crc_errors+' · discarded revolutions: '+data.metadata.dropped_revolutions : ''}`;
    buildEvents(); render();
  } catch (error) { if (requestId === loadSequence) message(error.message); }
  finally { if (requestId === loadSequence) { $('generate').disabled = false; document.querySelector('.scan-panel').setAttribute('aria-busy','false'); } }
}
function seekTo(i) { index = Math.max(0,Math.min(session.frames.length-1, i)); elapsed = session.frames[index].observation.received_ms - origin(); render(); }
function buildEvents() {
  $('events').replaceChildren(); $('timeline').replaceChildren();
  $('eventCount').textContent = `${session.events.length} ${session.events.length===1?'event':'events'}`;
  const pending = new Map(), intervals=[];
  session.events.forEach(event => {
    const tr = document.createElement('tr'); tr.dataset.time = event.t_ms;
    const detail = event.type === 'health' ? labels[event.state] || event.state.replaceAll('_',' ') : event.type === 'candidate_start' ? 'Proximity threshold confirmed' : `${event.reason === 'clear' ? 'Surface cleared' : event.reason.replaceAll('_',' ')}${event.incomplete ? ' · incomplete' : ' · complete'}`;
    const names={health:'Sensor status',candidate_start:'Candidate started',candidate_end:'Candidate ended'};
    const values = [time(event.t_ms-origin())+' s', names[event.type] || event.type.replaceAll('_',' '), detail, event.min_sensor_range_m == null ? '—' : event.min_sensor_range_m.toFixed(2)+' m'];
    values.forEach((value,j) => { const td=document.createElement('td'); if(j===0) { const button=document.createElement('button'); button.textContent=value; button.onclick=()=>seekTo(indexAtTime(event.t_ms)); td.append(button); } else if(j===1){const span=document.createElement('span');span.className='event-name'+(event.type.startsWith('candidate')?' candidate':'');span.textContent=value;td.append(span);}else td.textContent=value; tr.append(td); });
    $('events').append(tr);
    const key=event.candidate_id ?? event.track_id ?? 'legacy';
    if(event.type==='candidate_start')pending.set(key,event);
    if(event.type==='candidate_end'&&pending.has(key)){intervals.push({start:pending.get(key),end:event});pending.delete(key);}
  });
  const lanes=[];
  for(const interval of intervals.sort((a,b)=>a.start.t_ms-b.start.t_ms)){
    const {start,end}=interval,t=start.t_ms;
    let lane=lanes.findIndex(until=>until<=t);if(lane<0)lane=lanes.length;lanes[lane]=end.t_ms;
    const marker=document.createElement('button');marker.style.left=`${100*(t-origin())/(duration()||1)}%`;marker.style.width=`${Math.max(.5,100*(end.t_ms-t)/(duration()||1))}%`;
    marker.style.top=`${lane*8}px`;marker.style.height='6px';marker.className=end.incomplete?'incomplete':'';
    marker.title=`${start.track_id?'T'+start.track_id+' · ':''}Candidate ${time(t-origin())}–${time(end.t_ms-origin())} s${end.incomplete?' (incomplete)':''}`;
    marker.setAttribute('aria-label',marker.title);marker.onclick=()=>seekTo(indexAtTime(t));$('timeline').append(marker);
  }
  $('timeline').style.height=`${Math.max(1,lanes.length)*8}px`;
}
function render() {
  if(!session) return;
  const f=session.frames[index], r=f.observation, displayed=f.displayScan;
  $('seek').value=index; $('clock').textContent=`${time(r.received_ms-origin())} / ${time(duration())} s`;
  $('health').textContent=labels[f.health] || 'Waiting'; $('health').className='pill'+(f.health==='ok'?'':' bad');
  $('range').textContent=f.min_sensor_range_m==null?'—':f.min_sensor_range_m.toFixed(2);
  $('detection').textContent=f.active?'Candidate active':'No candidate';
  $('age').textContent=displayed?`${(r.received_ms-displayed.t_ms).toFixed(0)} ms${r.type==='tick'?' · held scan':''}`:'No valid scan';
  $('tilt').textContent=displayed?`${displayed.tilt_deg.toFixed(1)}°${displayed.tilt_basis?' (assumed)':''}`:'—';
  $('sequence').textContent=`${index+1} / ${session.frames.length}`;
  $('coverageNote').hidden=!(session.calibration?.blocked_sectors.length);
  $('surfaceTracks').replaceChildren();
  for(const track of f.tracks || []){
    const badge=document.createElement('span');badge.className='surface-track'+(track.active?' active':'')+(!track.observed?' coasting':'');
    badge.textContent=`T${track.track_id}${track.ambiguous?' ?':''} · ${Math.hypot(track.x_m,track.y_m).toFixed(2)} m${!track.observed?' · held':''}`;
    badge.title=`Relative velocity ${track.vx_mps.toFixed(2)}, ${track.vy_mps.toFixed(2)} m/s${track.ambiguous?' · ambiguous association':''}`;$('surfaceTracks').append(badge);
  }
  const proxies=(f.tracks||[]).filter(t=>t.active&&t.body_clearance_proxy_m!=null).map(t=>t.body_clearance_proxy_m);
  $('bodyProxyFact').hidden=!session.calibration?.body_proxy_enabled;$('bodyProxy').textContent=proxies.length?`${Math.min(...proxies).toFixed(2)} m · estimate`:'—';
  document.querySelectorAll('#events tr').forEach(tr=> { const t=Number(tr.dataset.time); tr.className=t>r.received_ms?'future':Math.abs(t-r.received_ms)<1?'current':''; });
  draw(f);
  window.dispatchEvent(new CustomEvent('bike360:frame',{detail:{elapsed_seconds:(r.received_ms-origin())/1000,
    playing,speed:Number($('speed').value),metadata:session.metadata,recording:session.recording}}));
}
function draw(frame) {
  const canvas=$('scan'), rect=canvas.getBoundingClientRect(), dpr=window.devicePixelRatio||1;
  canvas.width=Math.round(rect.width*dpr);canvas.height=Math.round(rect.height*dpr);
  const ctx=canvas.getContext('2d');ctx.scale(dpr,dpr);
  const w=rect.width,h=rect.height,cx=w/2,cy=h/2+5,scale=Math.min(w,h)*.074;
  ctx.clearRect(0,0,w,h);
  const threshold=session.config.distance_m;
  for(const [start,end] of session.calibration?.blocked_sectors || []){
    const span=(end-start+360)%360 || 360;
    ctx.beginPath();ctx.moveTo(cx,cy);ctx.arc(cx,cy,6*scale,-Math.PI/2-start*Math.PI/180,-Math.PI/2-(start+span)*Math.PI/180,true);ctx.closePath();ctx.fillStyle='#7f8a9419';ctx.fill();
  }
  // Configured passing sector is 45..135 degrees; canvas left is rider left.
  ctx.beginPath();ctx.moveTo(cx,cy);ctx.arc(cx,cy,threshold*scale,Math.PI*1.25,Math.PI*.75,true);ctx.closePath();ctx.fillStyle='#5f8c7810';ctx.fill();ctx.strokeStyle='#5f8c7840';ctx.stroke();
  ctx.lineWidth=1;
  [1,2,3,4,5,6].forEach(r=>{ctx.beginPath();ctx.arc(cx,cy,r*scale,0,Math.PI*2);ctx.strokeStyle=r%2?'#e9edef':'#dce3e5';ctx.stroke();if(r%2===0&&(r<6||w>=480)){ctx.fillStyle='#89959d';ctx.font='9px monospace';ctx.fillText(`${r} m`,cx+r*scale+4,cy-5);}});
  ctx.setLineDash([2,5]);ctx.strokeStyle='#d4dde0';ctx.beginPath();ctx.moveTo(cx,35);ctx.lineTo(cx,h-45);ctx.moveTo(18,cy);ctx.lineTo(w-18,cy);ctx.stroke();ctx.setLineDash([]);
  ctx.fillStyle='#7b8991';ctx.font='10px -apple-system, sans-serif';ctx.textAlign='center';ctx.fillText('Forward · 0°',cx,23);ctx.fillText('Rear · 180°',cx,h-38);ctx.textAlign='left';ctx.fillText('Left',18,cy-12);ctx.textAlign='right';ctx.fillText('Right',w-18,cy-12);ctx.textAlign='left';
  const row=frame.displayScan || frame.display_observation || frame.observation, validFrame=frame.health==='ok';
  if(row.type==='scan') for(const p of row.points) {
    const a=p.angle_deg*Math.PI/180,x=cx-Math.sin(a)*p.range_m*scale,y=cy-Math.cos(a)*p.range_m*scale;
    if(!Number.isFinite(x)||!Number.isFinite(y)||p.range_m<=0) continue;
    const near=((p.angle_deg%360+360)%360)>=45&&((p.angle_deg%360+360)%360)<=135&&p.range_m<=threshold;
    ctx.fillStyle=!validFrame||p.valid===false?'#a6b0b6':near?'#b8793e':'#528779';ctx.globalAlpha=validFrame&&p.valid!==false?.85:.35;
    ctx.beginPath();ctx.arc(x,y,near?2.8:1.8,0,Math.PI*2);ctx.fill();
  }
  ctx.globalAlpha=1;ctx.fillStyle='#344c48';ctx.fillRect(cx-4,cy-8,8,16);ctx.beginPath();ctx.moveTo(cx,cy-17);ctx.lineTo(cx-4,cy-11);ctx.lineTo(cx+4,cy-11);ctx.fill();
  if(session.calibration?.body_proxy_enabled){
    const c=session.calibration;ctx.strokeStyle='#7c8984';ctx.setLineDash([2,3]);
    ctx.strokeRect(cx+(c.sensor_left_m-c.body_half_width_m)*scale,cy+(c.sensor_forward_m-c.body_half_length_m)*scale,2*c.body_half_width_m*scale,2*c.body_half_length_m*scale);ctx.setLineDash([]);
  }
  if(validFrame)for(const track of frame.tracks || []){
    if(!track.surface||(!track.active&&track.surface.near_points===0))continue;const b=track.surface.bounds;
    ctx.strokeStyle=track.active?'#ae682d':'#66887b';ctx.lineWidth=1;ctx.setLineDash(track.observed?[]:[3,3]);
    const x=cx-b.y_max*scale,y=cy-b.x_max*scale,bw=(b.y_max-b.y_min)*scale,bh=(b.x_max-b.x_min)*scale;
    ctx.strokeRect(x-4,y-4,Math.max(8,bw+8),Math.max(8,bh+8));ctx.setLineDash([]);
    ctx.fillStyle=ctx.strokeStyle;ctx.font='10px monospace';ctx.fillText(`T${track.track_id}${track.ambiguous?' ?':''}`,x-3,y-9);
  }
  if(!validFrame){ctx.fillStyle='#fbfcfcf5';ctx.fillRect(cx-110,cy+32,220,48);ctx.fillStyle='#98612b';ctx.font='11px -apple-system, sans-serif';ctx.textAlign='center';ctx.fillText(labels[frame.health]||'No valid observation',cx,cy+50);ctx.fillStyle='#7b8991';ctx.font='10px -apple-system, sans-serif';ctx.fillText('Coverage unavailable',cx,cy+67);ctx.textAlign='left';}
}
function download(name,text,type) { const url=URL.createObjectURL(new Blob([text],{type}));const a=document.createElement('a');a.href=url;a.download=name;a.click();setTimeout(()=>URL.revokeObjectURL(url),1000); }
$('generate').onclick=()=>load();
$('threshold').onchange=()=>load(importedRows,inputMode);
$('wire').onclick=()=>load(null,'wire');
$('wireCorrupt').onchange=()=>{if(inputMode==='wire')load(null,'wire');};
$('scenario').onchange=()=>load();$('fault').onchange=()=>load();
$('calibrationForm').onsubmit=event=>{
  event.preventDefault();
  try{
    const text=$('blockedSectors').value.trim();
    const blocked=text?text.split(/[,;]/).map(part=>{const pair=part.trim().split(':');if(pair.length!==2||pair.some(v=>!v.trim()||!Number.isFinite(Number(v))))throw Error('Use start:end intervals, for example 150:210, 330:15.');return pair.map(Number);}):[];
    calibrationOverride={yaw_deg:Number($('mountYaw').value),sensor_forward_m:Number($('mountForward').value),sensor_left_m:Number($('mountLeft').value),
      body_half_length_m:Number($('bodyHalfLength').value),body_half_width_m:Number($('bodyHalfWidth').value),body_proxy_enabled:$('bodyProxyEnabled').checked,blocked_sectors:blocked};
    load(importedRows,inputMode);
  }catch(error){message(error.message);}
};
$('play').onclick=()=>{if(!session)return;if(index===session.frames.length-1)seekTo(0);playing=!playing;playbackButton();lastTime=performance.now();render();};
$('speed').onchange=()=>render();
window.addEventListener('bike360:pause',()=>{playing=false;playbackButton();});
$('restart').onclick=()=>{if(session)seekTo(0);};$('seek').oninput=()=>{if(session)seekTo(Number($('seek').value));};
$('import').onchange=async event=>{const file=event.target.files[0];if(!file)return;try{if(file.size>8*1024*1024)throw Error('Maximum recording size is 8 MB');const text=await file.text();let recording;try{const value=JSON.parse(text);if(value&&value.schema)recording=value;}catch{}if(!recording)recording=text.split(/\r?\n/).filter(s=>s.trim()).map((line,i)=>{try{return JSON.parse(line);}catch{throw Error(`Invalid JSON on line ${i+1}`);}});calibrationOverride=null;await load(recording);}catch(error){message(error.message);}event.target.value='';};
$('exportBundle').onclick=()=>{if(session)download(`bike360-${source}.bike360.json`,JSON.stringify(session.recording,null,2),'application/json');};
$('export').onclick=()=>{if(session)download(`bike360-${source}.jsonl`,session.frames.map(f=>JSON.stringify(f.observation)).join('\n')+'\n','application/x-ndjson');};
$('exportEvents').onclick=()=>{if(session)download('bike360-events.json',JSON.stringify({source,metadata:session.metadata,config:session.config,summary:session.summary,events:session.events},null,2),'application/json');};
window.addEventListener('resize',render);
document.querySelectorAll('.export-options button').forEach(button=>button.addEventListener('click',()=>{document.querySelector('.export-menu').open=false;}));
document.addEventListener('click',event=>{const menu=document.querySelector('.export-menu');if(!menu.contains(event.target))menu.open=false;});
document.addEventListener('keydown',event=>{if(event.key==='Escape')document.querySelector('.export-menu').open=false;});
function animate(now){if(playing&&session){elapsed+=(now-lastTime)*Number($('speed').value);const target=origin()+elapsed;while(index<session.frames.length-1&&session.frames[index+1].observation.received_ms<=target)index++;render();if(index===session.frames.length-1){playing=false;playbackButton();render();}}lastTime=now;requestAnimationFrame(animate);}requestAnimationFrame(animate);load();
