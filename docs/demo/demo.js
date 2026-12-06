/* Serves the saved answers instead of a console, and lets the measurements move. Nothing is sent anywhere. */
(function () {
  if (!/[?&]demo=/.test(location.search)) history.replaceState(null, "", "?demo=auto&rotate=PPSA38500,PPSA01603,PPSA08330,PPSA12544,PPSA07631");
  var real = window.fetch, drift = {};
  var MOVE = { temperature: 2, temp_cpu: 2, temp_soc_max: 2, temp_soc_avg: 1, power: 18, gpu_power: 10, fan: 4, cpu_load: 12, gpu_clock: 60 };
  function reply(body, status) { return Promise.resolve(new Response(JSON.stringify(body), { status: status || 200, headers: { "Content-Type": "application/json" } })); }
  window.fetch = function (url, opt) {
    if (opt && opt.method && opt.method !== "GET") return reply({ error: "This is a demo: nothing is saved." }, 403);
    url = String(url);
    if (url === "metrics") return real("metrics.txt");
    if (url !== "api/state") return real(url + ".json");
    return real("api/state.json").then(function (r) { return r.json(); }).then(function (s) {
      for (var k in MOVE) {
        drift[k] = Math.max(-1, Math.min(1, (drift[k] || 0) + (Math.random() - 0.5) * 0.6));
        if (typeof s.readings[k] === "number") s.readings[k] = Math.round((s.readings[k] + drift[k] * MOVE[k]) * 10) / 10;
      }
      return reply(s);
    });
  };
  document.addEventListener("error", function (e) { if (e.target && e.target.tagName === "IMG") e.target.style.visibility = "hidden"; }, true);
})();
