(async () => {
  try {
    var errs = [];
    window.addEventListener('error', function (e) {
      errs.push('onerror: ' + (e.message || '') + ' @' + (e.filename || '').split('/').pop() + ':' + e.lineno);
    });
    window.addEventListener('unhandledrejection', function (e) {
      errs.push('reject: ' + String(e.reason && e.reason.message || e.reason));
    });
    var ce = console.error;
    console.error = function () {
      errs.push('console.error: ' + Array.prototype.slice.call(arguments).join(' ').slice(0, 160));
      ce.apply(console, arguments);
    };
    var mode = window.__PROBE_MODE || 0, secs = window.__PROBE_SECS || 60;
    document.querySelectorAll('#modes .mode')[mode].click();
    await new Promise(r => setTimeout(r, 150));
    document.getElementById('btn-start').click();
    await new Promise(r => setTimeout(r, 1300));
    var M = window.__RIFT__.M;
    for (var s = 0; s < secs; s++) {
      for (var f = 0; f < 60; f++) M._vr_update(1 / 60);
      if (s === 20) { document.getElementById('btn-shop').click(); }
      if (s === 30) { document.getElementById('btn-econ').click(); }
      if (s === 40) {
        document.querySelector('#modal-close, .modal .close, #shop-close') &&
          document.querySelector('#modal-close, .modal .close, #shop-close').click();
      }
    }
    return JSON.stringify({ mode: mode, errors: errs.slice(0, 8), count: errs.length });
  } catch (e) { return 'ERR ' + e.message; }
})()
