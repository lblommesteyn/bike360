'use strict';
(() => {
  const get = id => document.getElementById(id);
  const video = get('referenceVideo');
  let frame = null, recording = null, objectUrl = null, fileName = null, playPending = false;

  function settings() {
    const offset = Number(get('videoOffset').value), rate = Number(get('videoRate').value);
    if (!get('videoOffset').value.trim() || !get('videoRate').value.trim()
        || !Number.isFinite(offset) || Math.abs(offset) > 86400
        || !Number.isFinite(rate) || rate < 0.5 || rate > 2) {
      throw Error('Use a finite offset within one day and a clock rate between 0.5 and 2.');
    }
    return {offset_seconds:offset, rate, file_name:fileName || frame?.metadata.video_sync?.file_name || null};
  }

  function save() {
    const value = settings();
    if (frame) {
      frame.metadata.video_sync = value;
      frame.recording.metadata.video_sync = value;
    }
    return value;
  }

  function synchronize(force = false) {
    if (!frame || !objectUrl || video.readyState === 0 || !get('followVideo').checked) return;
    try {
      const alignment = settings();
      const target = frame.elapsed_seconds*alignment.rate + alignment.offset_seconds;
      const covered = Number.isFinite(video.duration) && target >= 0 && target < video.duration;
      get('videoCoverage').hidden = covered;
      if (!covered) { video.pause(); return; }
      video.playbackRate = frame.speed*alignment.rate;
      if (force || Math.abs(video.currentTime-target) > (frame.playing ? 0.2 : 0.02)) video.currentTime = target;
      if (frame.playing && video.paused && !playPending) {
        playPending = true;
        video.play().catch(error => {
          if(error.name !== 'AbortError' && frame?.playing) get('videoNote').textContent = 'Video playback was blocked by the browser. Press play in the video controls to enable playback.';
        }).finally(() => { playPending = false; });
      } else if (!frame.playing) video.pause();
    } catch (error) { get('videoNote').textContent = error.message; }
  }

  window.addEventListener('bike360:frame', event => {
    frame = event.detail;
    if (recording !== frame.recording) {
      recording = frame.recording;
      const value = frame.metadata.video_sync || {offset_seconds:0,rate:1};
      get('videoOffset').value = value.offset_seconds;
      get('videoRate').value = value.rate;
      if (fileName && value.file_name && value.file_name !== fileName) {
        get('videoNote').textContent = 'The selected video filename differs from the saved reference. Alignment has not been verified.';
      }
    }
    synchronize();
  });
  window.addEventListener('bike360:pause', () => { video.pause(); if(frame)frame={...frame,playing:false}; });

  get('videoFile').onchange = event => {
    const file = event.target.files[0];
    if (!file) return;
    video.pause();
    if (objectUrl) URL.revokeObjectURL(objectUrl);
    objectUrl = URL.createObjectURL(file);
    fileName = file.name;
    video.src = objectUrl;
    video.muted = true;
    get('videoNote').textContent = `${fileName} · local reference, manual alignment. Video bytes are not uploaded or exported.`;
    try { save(); } catch (error) { get('videoNote').textContent = error.message; }
    event.target.value = '';
  };
  video.onloadedmetadata = () => synchronize(true);
  video.onerror = () => { get('videoNote').textContent = 'The browser could not decode this video. Choose a supported file or codec.'; };
  for (const id of ['videoOffset','videoRate']) get(id).onchange = () => {
    try { save(); synchronize(true); } catch (error) { get('videoNote').textContent = error.message; }
  };
  get('applyVideoSync').onclick = () => {
    try { save(); synchronize(true); } catch (error) { get('videoNote').textContent = error.message; }
  };
  get('followVideo').onchange = () => {
    if (get('followVideo').checked) synchronize(true);
    else get('videoCoverage').hidden = true;
  };
  get('alignVideo').onclick = () => {
    if (!frame || !objectUrl || video.readyState === 0) {
      get('videoNote').textContent = 'Load a replay and a video before aligning frames.';
      return;
    }
    const current = video.currentTime;
    window.dispatchEvent(new Event('bike360:pause'));
    frame = {...frame,playing:false};
    video.pause();
    try {
      const value = settings();
      get('videoOffset').value = (current-frame.elapsed_seconds*value.rate).toFixed(3);
      save(); synchronize(true);
      get('videoNote').textContent = `${fileName} · manually aligned at replay ${frame.elapsed_seconds.toFixed(2)} s. Alignment accuracy is unverified.`;
    } catch (error) { get('videoNote').textContent = error.message; }
  };
  window.addEventListener('beforeunload', () => { if (objectUrl) URL.revokeObjectURL(objectUrl); });
})();
