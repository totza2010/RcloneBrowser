"use strict";

// The Web UI's whole conversation with the daemon. See docs/WEB-UI.md.
//
// Three things here are deliberate and worth knowing before changing anything:
//
//   * the secret travels in the Authorization header and nowhere else. It is
//     never put in a URL, because URLs end up in logs, in history and in the
//     Referer of anything the page links to.
//   * that secret is either a session, handed out for the administrator
//     password, or the token the daemon printed. The page cannot tell them
//     apart and does not need to: both are "Bearer <something>".
//   * the event stream is read with fetch() rather than EventSource, because
//     EventSource cannot send a header. The alternative -- accepting the
//     secret as a query parameter for that one endpoint -- would have put it
//     in a URL after all.

// Where the page is served from, ending in a slash: "/" when it is opened
// straight from the daemon, "/n/saltbox/" when a hub hands it on. Every
// address the page asks for is built on it (at()), never written from the
// root, so the same page works under whatever prefix it is given.
const BASE = location.pathname.replace(/[^/]*$/, "");
const at = (path) => BASE + String(path).replace(/^\/+/, "");

// The secret, kept by where the page is. Every machine under /n/ is reached
// through one hub, and signing in there is signing in to the hub
// (ApiServer::relayToNode), so they all share one secret: signed in once,
// signed in on every machine. Any other prefix -- a proxy of somebody's own
// putting two daemons under one domain -- is a daemon of its own, kept apart.
const KEY = BASE === "/" ? "rb.token"
  : BASE.startsWith("/n/") ? "rb.token:/n/"
  : "rb.token:" + BASE;
const THEME_KEY = "rb.theme";

// Under a hub with nothing kept yet: the hub's own page at the root may have
// been signed in to already, with the same secret.
let secret = localStorage.getItem(KEY) ||
  (BASE.startsWith("/n/") ? localStorage.getItem("rb.token") || "" : "");
let tab = "remotes";
// Whether the box on screen was opened by an address, and so goes with it.
let routedBox = false;
let logFor = "";
let auth = { passwordSet: false, user: "admin" };

const state = {
  system: {},
  jobs: [],
  queue: [],
  tasks: [],
  schedules: [],
  history: [],
  remotes: [],
};

// Where the file browser is standing.
const browsing = {
  remote: "", path: "", entries: [], error: "", loading: false,
  // The row a command for one thing acts on -- the last one clicked.
  chosen: "",
  // Every row chosen: one with a click, more with Ctrl or Shift or the box
  // beside each. Delete, Copy and Move act on all of them.
  picked: new Set(),
  // The rows in the order they are drawn, for Shift to pick a run of.
  order: [],
};

// The rows chosen, as entries; the one chosen when there is only that.
function pickedEntries() {
  const paths = browsing.picked.size ? browsing.picked : new Set(browsing.chosen ? [browsing.chosen] : []);
  return browsing.entries.filter((e) => paths.has(e.path));
}

const $ = (id) => document.getElementById(id);

// Jobs started from the file browser, and the folder that was on screen when
// each began -- so it can be read again when the job ends, if it is still
// the one being looked at.
const watching = new Map();

// Everything that came from outside goes through this before it becomes
// HTML. Task names, remote paths and file names are all somebody else's text.
function esc(value) {
  return String(value === undefined || value === null ? "" : value)
    .replace(/&/g, "&amp;")
    .replace(/</g, "&lt;")
    .replace(/>/g, "&gt;")
    .replace(/"/g, "&quot;");
}

function bytes(n) {
  if (n === undefined || n === null || n < 0) return "";
  if (!n) return "0 B";
  const units = ["B", "KB", "MB", "GB", "TB"];
  let i = 0;
  while (n >= 1024 && i < units.length - 1) {
    n /= 1024;
    i += 1;
  }
  return (i === 0 ? n : n.toFixed(1)) + " " + units[i];
}

function seconds(s) {
  if (!s && s !== 0) return "";
  const m = Math.floor(s / 60);
  const r = Math.floor(s % 60);
  return m ? m + "m " + r + "s" : r + "s";
}

function when(iso) {
  if (!iso) return "";
  const d = new Date(iso);
  return isNaN(d) ? iso : d.toLocaleString();
}

// ---- light or dark --------------------------------------------------------

function applyTheme(theme) {
  document.documentElement.setAttribute("data-theme", theme);
  const button = $("theme-toggle");
  if (button) button.textContent = theme === "light" ? "Dark" : "Light";
  // The pictures of the remotes come in two shades, one for each.
  if ($("remote-list") && state.remotes.length) drawRemotes();
}

function startTheme() {
  // A choice already made wins. Otherwise follow the machine: somebody whose
  // desktop is light did not ask for a dark page.
  const stored = localStorage.getItem(THEME_KEY);
  if (stored) {
    applyTheme(stored);
    return;
  }
  const dark = window.matchMedia
    ? window.matchMedia("(prefers-color-scheme: dark)").matches
    : true;
  applyTheme(dark ? "dark" : "light");
}

// ---- talking to the daemon ------------------------------------------------

async function api(method, path, body, signal) {
  return apiTo(at("api/v1" + path), method, body, signal);
}

// The same, to an address given whole: the hub's own, for one (hubApi()).
async function apiTo(url, method, body, signal) {
  const options = { method: method, headers: {} };
  // Dropped when asked: the daemon stops what it was doing for whoever goes.
  if (signal) options.signal = signal;
  if (secret) {
    options.headers["Authorization"] = "Bearer " + secret;
  }
  if (body !== undefined) {
    options.headers["Content-Type"] = "application/json";
    options.body = JSON.stringify(body);
  }

  const response = await fetch(url, options);
  const text = await response.text();

  let data = null;
  try {
    data = text ? JSON.parse(text) : null;
  } catch (e) {
    data = text; // a log comes back as plain text
  }
  return { status: response.status, data: data };
}

// A command, with whatever the daemon said if it refused. Its refusals carry
// reasons -- "that task is already running", "its last run has not finished"
// -- and showing them is the entire difference between this and a UI where
// nothing happens and nobody knows why.
async function command(method, path, body) {
  try {
    const answer = await api(method, path, body);
    if (answer.status >= 400) {
      toast(reasonFrom(answer));
      return false;
    }
    return true;
  } catch (e) {
    toast("could not reach the daemon");
    return false;
  }
}

function reasonFrom(answer) {
  if (answer.data && answer.data.error) return answer.data.error;
  return "the daemon answered " + answer.status;
}

let toastTimer = 0;
function toast(message) {
  const box = $("toast");
  box.textContent = message;
  box.classList.remove("hidden");
  clearTimeout(toastTimer);
  toastTimer = setTimeout(() => box.classList.add("hidden"), 6000);
}

// ---- the gate -------------------------------------------------------------

async function secretWorks() {
  if (!secret) return false;
  try {
    const answer = await api("GET", "/system");
    return answer.status === 200;
  } catch (e) {
    return false;
  }
}

// ---- the page's language ----------------------------------------------------
//
// The page is written in English. A language's file, /i18n/<language>.json,
// says what to say instead: {"Run": "…", "Sign out": "…"}. Whatever it does
// not have stays in English, so a translation can be done a part at a time.

const i18n = { language: "en", words: {}, available: [] };

function t(text) {
  return Object.prototype.hasOwnProperty.call(i18n.words, text) ? i18n.words[text] : text;
}

async function startLanguage() {
  try {
    const answer = await fetch(at("api/v1/languages"));
    i18n.available = answer.ok ? await answer.json() : [];
  } catch (e) {
    i18n.available = [];
  }
  let wanted = "";
  try { wanted = localStorage.getItem("rb.language") || ""; } catch (e) { /* private window */ }
  const names = i18n.available.map((l) => l.language);
  if (!wanted) {
    const own = (navigator.language || "en").replace("-", "_");
    wanted = names.includes(own) ? own : names.includes(own.split("_")[0]) ? own.split("_")[0] : "en";
  }
  if (wanted !== "en" && names.includes(wanted)) {
    try {
      const answer = await fetch(at("i18n/" + encodeURIComponent(wanted) + ".json"));
      if (answer.ok) {
        i18n.words = await answer.json();
        i18n.language = wanted;
      }
    } catch (e) {
      /* stays in English */
    }
  }
  document.documentElement.lang = i18n.language;
  drawLanguageChoice();
}

// Only when there is more than one to choose from.
function drawLanguageChoice() {
  const box = $("language");
  if (!box) return;
  box.classList.toggle("hidden", i18n.available.length < 2);
  box.innerHTML = i18n.available.map((l) =>
    '<option value="' + esc(l.language) + '"' + (l.language === i18n.language ? " selected" : "") + ">" +
    esc(l.name) + "</option>").join("");
}

async function readAuth() {
  try {
    const answer = await api("GET", "/auth");
    if (answer.status === 200 && answer.data) auth = answer.data;
  } catch (e) {
    // leave the defaults; the forms below still work
  }
}

function showGate(message, form) {
  $("app").classList.add("hidden");
  $("gate").classList.remove("hidden");
  $("gate-error").textContent = message || "";

  const wanted = form || (auth.passwordSet ? "login" : "token");
  $("login-form").classList.toggle("hidden", wanted !== "login");
  $("token-form").classList.toggle("hidden", wanted !== "token");
  $("use-password").classList.toggle("hidden", !auth.passwordSet);
  $("token-why").textContent = auth.passwordSet
    ? "Paste the token the daemon printed when it started."
    : "No password has been set. Paste the token the daemon printed when it started.";

  $("login-user").value = auth.user || "admin";
  ($(wanted === "login" ? "login-password" : "gate-token")).focus();
}

$("login-form").addEventListener("submit", async (event) => {
  event.preventDefault();
  const answer = await api("POST", "/login", {
    user: $("login-user").value,
    password: $("login-password").value,
  });

  if (answer.status !== 200) {
    // The daemon's own words, including how long a locked-out guesser has to
    // wait. Replacing them with "sign-in failed" would hide the one thing
    // worth knowing.
    $("gate-error").textContent = reasonFrom(answer);
    return;
  }

  secret = answer.data.session;
  localStorage.setItem(KEY, secret);
  $("login-password").value = "";
  start();
});

$("token-form").addEventListener("submit", async (event) => {
  event.preventDefault();
  secret = $("gate-token").value.trim();
  if (!(await secretWorks())) {
    showGate("that token was not accepted", "token");
    return;
  }
  localStorage.setItem(KEY, secret);
  start();
});

$("use-token").addEventListener("click", () => showGate("", "token"));
$("use-password").addEventListener("click", () => showGate("", "login"));

$("sign-out").addEventListener("click", async () => {
  // Told to the daemon as well as forgotten here, so the session cannot be
  // used again by anything that copied it.
  try {
    await api("POST", "/logout");
  } catch (e) {
    // going anyway
  }
  localStorage.removeItem(KEY);
  secret = "";
  location.reload();
});

// ---- the password ---------------------------------------------------------

function openPassword() {
  $("passwordbox").classList.remove("hidden");
  $("current-wrap").classList.toggle("hidden", !auth.passwordSet);
  $("password-title").textContent = auth.passwordSet
    ? "Change the administrator password"
    : "Set an administrator password";
  $("password-error").textContent = "";
  $("password-new").value = "";
  $("password-again").value = "";
  $("password-current").value = "";
}

$("password-open").addEventListener("click", openPassword);
$("password-open-2").addEventListener("click", openPassword);
$("password-close").addEventListener("click", () =>
  $("passwordbox").classList.add("hidden"));

$("password-form").addEventListener("submit", async (event) => {
  event.preventDefault();
  const wanted = $("password-new").value;

  if (wanted !== $("password-again").value) {
    $("password-error").textContent = "the two do not match";
    return;
  }

  const answer = await api("POST", "/password", {
    current: $("password-current").value,
    new: wanted,
  });

  if (answer.status !== 200) {
    $("password-error").textContent = reasonFrom(answer);
    return;
  }

  // Setting the password signed everybody out, this page included. The
  // daemon handed back a session so that whoever just set it is not thrown
  // out of the page they are standing in.
  secret = answer.data.session;
  localStorage.setItem(KEY, secret);
  auth.passwordSet = true;

  $("passwordbox").classList.add("hidden");
  $("no-password").classList.add("hidden");
  toast("the password was set; everyone else was signed out");
});

// ---- the live stream ------------------------------------------------------

function setLive(on) {
  $("live").classList.toggle("live", on);
  $("live").title = on ? "listening for events" : "not connected";
}

// Reads text/event-stream by hand. Reconnects on its own: a laptop that slept
// comes back to a dead socket, and a dashboard that needs a reload after every
// nap is a dashboard nobody leaves open.
async function listen() {
  for (;;) {
    try {
      const response = await fetch(at("api/v1/events"), {
        headers: { "Authorization": "Bearer " + secret },
      });
      if (response.status === 401) {
        setLive(false);
        await readAuth();
        showGate("the session ended");
        return;
      }

      setLive(true);
      const reader = response.body.getReader();
      const decoder = new TextDecoder();
      let buffer = "";

      for (;;) {
        const chunk = await reader.read();
        if (chunk.done) break;
        buffer += decoder.decode(chunk.value, { stream: true });

        let cut;
        while ((cut = buffer.indexOf("\n\n")) >= 0) {
          handleEvent(buffer.slice(0, cut));
          buffer = buffer.slice(cut + 2);
        }
      }
    } catch (e) {
      // fall through to the wait below
    }

    setLive(false);
    await new Promise((done) => setTimeout(done, 3000));
  }
}

function handleEvent(block) {
  let name = "";
  let payload = "";
  for (const line of block.split("\n")) {
    if (line.startsWith("event: ")) name = line.slice(7).trim();
    else if (line.startsWith("data: ")) payload += line.slice(6);
    // a line starting with ':' is the keep-alive comment, and is ignored
  }
  if (!name || !payload) return;

  let data;
  try {
    data = JSON.parse(payload);
  } catch (e) {
    return;
  }

  if (name === "job") {
    const at = state.jobs.findIndex((j) => j.requestId === data.requestId);
    if (at >= 0 && state.jobs[at].running && !data.running) tellJobEnded(data);
    if (at >= 0) state.jobs[at] = data;
    else state.jobs.unshift(data);

    if (!data.running && watching.has(data.requestId)) {
      const was = watching.get(data.requestId);
      watching.delete(data.requestId);
      if (was.remote === browsing.remote && was.path === browsing.path) {
        browse(browsing.remote, browsing.path);
      }
    }

    // A job that ended changes the queue and the history too, and neither of
    // those announces itself in as much detail.
    if (!data.running) refresh();
    else draw();

    // Its box, if it is open, says what it says now -- not what it said
    // when it was opened. At most once a second: a transfer's figures come
    // that often, and each drawing asks for the end of its log.
    if (routedBox && location.hash === "#/jobs/" + encodeURIComponent(data.requestId)) {
      const now = Date.now();
      if (now - jobBoxDrawn >= 1000) {
        jobBoxDrawn = now;
        openJob(data.requestId, true);
      }
    }
    return;
  }

  // The remotes changed, somewhere: read them again, and leave a remote that
  // is no longer there rather than go on showing it.
  if (name === "remotes") {
    const names = data.remotes || [];
    if (browsing.remote && !names.includes(browsing.remote)) {
      toast(browsing.remote + ": is no longer a remote");
      browsing.remote = "";
      browsing.path = "";
      browsing.entries = [];
      browsing.picked = new Set();
      browsing.chosen = "";
      setAddress("#/remotes", false);
    }
    refresh();
    return;
  }

  if (name === "queue" || name === "schedule" || name === "hello" || name === "tasks") {
    refresh();
  }
}

// ---- telling whoever has this page open ------------------------------------

// Kept in this browser alone: it is this browser that shows the notice.
function notifying() {
  try {
    return localStorage.getItem("rb.notify") === "1" &&
           "Notification" in window && Notification.permission === "granted";
  } catch (e) {
    return false;
  }
}

function tellJobEnded(job) {
  if (job.kind !== "transfer" || !notifying()) return;
  const how = job.state === "error" ? "Failed" : job.state === "stopped" ? "Stopped" : "Finished";
  try {
    new Notification("RcloneBrowser — " + how.toLowerCase(), {
      body: how + ": " + (job.info || job.source || ""),
      tag: job.requestId,
    });
  } catch (e) {
    /* some browsers will only show one from a service worker */
  }
}

async function switchNotifying(on) {
  if (on && "Notification" in window && Notification.permission !== "granted") {
    const answer = await Notification.requestPermission();
    if (answer !== "granted") {
      toast("this browser was not allowed to show notifications");
      on = false;
    }
  }
  try { localStorage.setItem("rb.notify", on ? "1" : "0"); } catch (e) { /* private window */ }
  drawJobs();
}

$("tab-jobs").addEventListener("change", (event) => {
  if (event.target.id === "jobs-notify") switchNotifying(event.target.checked);
});

// ---- the page's own questions -------------------------------------------------
//
// What prompt() and confirm() did, without the browser's grey box: drawn as
// the page is, readable at any width, and on top of whatever box is open.
// Enter answers, Escape or a click outside takes it back.

function ask(options) {
  return new Promise((resolve) => {
    const box = $("askbox");
    const input = $("ask-value");
    const lines = String(options.text || "").split("\n");
    // The first line is the question; the rest, if any, is what it means.
    $("ask-title").textContent = options.title || lines[0];
    $("ask-text").textContent = options.title ? lines.join("\n") : lines.slice(1).join("\n").trim();
    $("ask-text").classList.toggle("hidden", !$("ask-text").textContent);
    const typing = options.value !== undefined;
    input.classList.toggle("hidden", !typing);
    input.readOnly = !!options.readOnly;
    input.value = typing ? String(options.value) : "";
    $("ask-yes").textContent = options.yes || "OK";
    $("ask-yes").className = options.danger ? "danger" : "";
    $("ask-no").classList.toggle("hidden", !!options.noCancel);
    box.classList.remove("hidden");
    (typing ? input : $("ask-yes")).focus();
    if (typing) input.select();

    const finish = (answer) => {
      box.classList.add("hidden");
      $("ask-form").removeEventListener("submit", yes);
      $("ask-no").removeEventListener("click", no);
      box.removeEventListener("mousedown", outside);
      document.removeEventListener("keydown", escape, true);
      resolve(answer);
    };
    const yes = (event) => { event.preventDefault(); finish(typing ? input.value : true); };
    const no = () => finish(typing ? null : false);
    const outside = (event) => { if (event.target === box) no(); };
    const escape = (event) => {
      if (event.key === "Escape") { event.stopPropagation(); no(); }
    };
    $("ask-form").addEventListener("submit", yes);
    $("ask-no").addEventListener("click", no);
    box.addEventListener("mousedown", outside);
    document.addEventListener("keydown", escape, true);
  });
}

// prompt(): the words typed, or null when it was taken back.
function askText(text, value) {
  return ask({ text: text, value: value === undefined ? "" : value });
}

// confirm(): true or false. What is asked about is irreversible more often
// than not, so the button says so in red when the question does.
function askYes(text) {
  const danger = /\b(delete|remove|take back|clear|stop|unmount|clean up)\b/i.test(String(text).split("\n")[0]);
  return ask({ text: text, danger: danger, yes: danger ? "Yes, do it" : "Yes" });
}

// ---- reading the current state -------------------------------------------

async function refresh() {
  const [system, jobs, queue, tasks, schedules, history, remotes, watches] =
    await Promise.all([
      api("GET", "/system"),
      api("GET", "/jobs"),
      api("GET", "/queue"),
      api("GET", "/tasks"),
      api("GET", "/schedules"),
      api("GET", "/history?limit=100" + historyFilter()),
      api("GET", "/remotes"),
      api("GET", "/watches"),
    ]);

  if (system.status === 401) {
    await readAuth();
    showGate("the session ended");
    return;
  }

  state.system = system.data || {};
  state.jobs = jobs.data || [];
  state.queue = queue.data || [];
  state.tasks = tasks.data || [];
  state.schedules = schedules.data || [];
  state.history = history.data || [];
  state.remotes = remotes.data || [];
  state.watches = (watches.data && watches.data.watches) || [];
  draw();
}

// ---- drawing --------------------------------------------------------------

function draw() {
  const s = state.system;
  $("version").textContent = s.rcloneVersion ? "rclone " + s.rcloneVersion : "";
  // All of it at a glance: how fast everything is moving together, and how
  // much is going on.
  $("summary").textContent =
    (s.transferring ? "⇅ " + bytes(s.speed || 0) + "/s · " : "") +
    (s.runningJobs || 0) + " running · " + (s.queued || 0) + " queued";
  $("queue-toggle").textContent = s.queueRunning ? "Pause queue" : "Start queue";
  $("no-password").classList.toggle("hidden", auth.passwordSet);

  drawJobs();
  drawQueue();
  drawTasks();
  drawRemotes();
  drawSchedules();
  drawHistory();
}

// Where a serve can be reached. The daemon does not know by what name this
// browser reached it, so the host is the page's own -- or the machine itself,
// when nothing else may reach it.
function serveAddress(job) {
  const serve = job.serve;
  const host = serve.everyone ? location.hostname : "127.0.0.1";
  const scheme = serve.protocol === "webdav" ? "http" : serve.protocol;
  return scheme + "://" + (host.includes(":") ? "[" + host + "]" : host) + ":" + serve.port + "/";
}

// The daemon's count of the files a run sends; from what it sent, for a
// daemon from before it said.
function filesToSend(stats) {
  if (stats.filesToTransfer !== undefined) return stats.filesToTransfer;
  return stats.sourceFiles !== undefined ? stats.sourceFiles : stats.totalTransfers;
}

function jobCard(job) {
  const stats = job.stats || {};
  const done = stats.totalBytes ? (stats.bytes / stats.totalBytes) * 100 : 0;
  const status = job.running ? "running" : (job.state || "finished");

  const figures = [];
  if (stats.totalBytes) {
    figures.push(bytes(stats.bytes) + " of " + bytes(stats.totalBytes));
  } else if (stats.bytes) {
    figures.push(bytes(stats.bytes));
  }
  if (job.running && stats.phase && stats.phase !== "transferring") figures.push(esc(stats.phase) + "…");
  // Out of the files this run sends, as the window counts them: rclone's own
  // total is the files begun so far ("0 of 2" for a folder of 328), and
  // every file of the source counts those already there ("0 of 328" when
  // one is to go).
  const allFiles = filesToSend(stats);
  if (stats.transfers || allFiles) figures.push((stats.transfers || 0) + (allFiles ? " of " + allFiles : "") + " files");
  if (stats.totalChecks) figures.push(stats.checks + " of " + stats.totalChecks + " checked");
  if (stats.deletes) figures.push(stats.deletes + " deleted");
  if (stats.errors) figures.push(stats.errors + " errors");
  if (stats.elapsedSeconds) figures.push(seconds(stats.elapsedSeconds));
  if (job.running && stats.speed) figures.push(bytes(stats.speed) + "/s");
  if (job.running && stats.etaSeconds > 0) figures.push(seconds(stats.etaSeconds) + " left");
  if (job.bandwidth) figures.push("limited to " + esc(job.bandwidth) + (job.bandwidth === "off" ? "" : "/s"));
  if (job.serve) {
    figures.push(job.serve.readOnly ? "read only" : "can be changed");
    figures.push(job.serve.user ? "log in as " + esc(job.serve.user) : "no log-in");
    figures.push(job.serve.everyone ? "other machines can reach it" : "this machine only");
  }
  figures.push("started by " + esc(job.startedBy || "?") +
    (job.askedBy ? ", asked by " + esc(job.askedBy) : ""));

  return (
    '<div class="card">' +
      '<div class="card-head">' +
        '<button class="name link" data-job-open="' + esc(job.requestId) + '" title="everything about this job">' +
          esc(job.info || job.kind) + "</button>" +
        '<span class="tag ' + esc(status) + '">' + esc(status) + "</span>" +
        (job.dryRun ? '<span class="tag">dry run</span>' : "") +
        '<div class="card-actions">' +
          '<button class="ghost small" data-log="' + esc(job.requestId) + '">Log</button>' +
          (job.running && job.stream
            ? '<button class="small" data-stream="' + esc(job.requestId) + '">Play</button>'
            : "") +
          (job.running && job.kind === "transfer"
            ? '<button class="ghost small" data-speed="' + esc(job.requestId) + '">Speed…</button>'
            : "") +
          (job.running && job.serve
            ? '<button class="ghost small" data-copy-text="' + esc(serveAddress(job)) + '">Copy address</button>'
            : "") +
          (job.running
            ? '<button class="danger small" data-stop="' + esc(job.requestId) + '">' +
              (job.kind === "mount" ? "Unmount" : "Stop") + "</button>"
            : "") +
        "</div>" +
      "</div>" +
      '<div class="path">' + esc(job.source) + " → " +
        esc(job.serve ? serveAddress(job) : job.dest) + "</div>" +
      (job.running && stats.totalBytes
        ? '<div class="bar"><span style="width:' + done.toFixed(1) + '%"></span></div>'
        : "") +
      '<div class="figures"><span>' + figures.join("</span><span>") + "</span></div>" +
      (job.running ? fileBars(stats.transferring || []) : "") +
    "</div>"
  );
}

// Each file on its way, with a bar of its own -- what the window's card
// shows under its overall bar.
function fileBars(files) {
  if (!files.length) return "";
  return '<div class="files">' + files.map((f) => {
    const known = f.percent >= 0;
    return '<div class="file">' +
      '<span class="file-name" title="' + esc(f.name) + '">' + esc(f.name) + "</span>" +
      (known
        ? '<span class="bar"><span style="width:' + Math.min(100, f.percent) + '%"></span></span>'
        : '<span class="muted">' + bytes(f.bytes) + "</span>") +
      '<span class="muted">' + (known ? f.percent + "% · " : "") + bytes(f.speed || 0) + "/s" +
        (known && f.etaSeconds > 0 ? " · " + seconds(f.etaSeconds) : "") + "</span>" +
    "</div>";
  }).join("") + "</div>";
}

// Running first, then the newest. The daemon hands jobs over in the order
// they were started and a live event put a new one at the top, so the same
// list came out in two different orders depending on how it had arrived.
function jobOrder(a, b) {
  if (a.running !== b.running) return a.running ? -1 : 1;
  return String(b.startedAt || "").localeCompare(String(a.startedAt || ""));
}

// A speed limit, asked for in words rclone takes.
async function askRate(what) {
  const asked = await askText("How fast may " + what + " go?\n\n" +
    "A speed per second such as 500k, 2M or 1.5G — or off for no limit.", "off");
  return asked === null ? null : asked.trim();
}

function drawJobs() {
  // How fast everything is moving together, and one place to slow it all.
  // Added up here from the jobs as each says how it is going: /system's sum
  // is read again only every 30 seconds, and stood still under cards that
  // moved every second (2026-10-21).
  const moving = state.jobs.filter((j) => j.running && j.kind === "transfer");
  const together = moving.reduce((sum, j) => sum + ((j.stats && j.stats.speed) || 0), 0);
  const head = moving.length
    ? '<div class="toolbar"><span id="jobs-together">' + moving.length + " transferring · <b>" +
      bytes(together) + "/s</b> together</span>" +
      '<button class="ghost small" data-speed-all="">Limit every running transfer…</button></div>'
    : "";
  // Only where a browser can show one: on HTTPS, or on this machine itself.
  const canNotify = "Notification" in window && window.isSecureContext;
  const tell = canNotify
    ? '<p class="muted"><label class="check"><input type="checkbox" id="jobs-notify"' +
      (notifying() ? " checked" : "") + "> Tell me in this browser when a transfer ends</label></p>"
    : "";
  $("tab-jobs").innerHTML = head + tell + (state.jobs.length
    ? state.jobs.slice().sort(jobOrder).map(jobCard).join("")
    : '<p class="empty">Nothing is running.</p>');
}

function drawQueue() {
  // The running entry is first and stays first, so nothing may move above
  // it and it does not move at all.
  const first = state.queue.length && state.queue[0].running ? 1 : 0;
  const last = state.queue.length - 1;
  const waiting = state.queue.length - first;

  const rows = state.queue.map((entry, i) => {
    const task = state.tasks.find((t) => t.id === entry.taskId);
    // Put there by a schedule, which is worth saying: taking it out is
    // taking that schedule's run away.
    const by = state.schedules.find((s) => s.requestId && s.requestId === entry.requestId);
    const move = (to, label, title, can) =>
      '<button class="ghost small" title="' + title + '" data-queue-move="' +
        esc(entry.requestId) + '" data-to="' + to + '"' + (can ? "" : " disabled") + ">" +
        label + "</button>";
    return (
      "<tr>" +
        '<td class="muted">' + (i + 1) + "</td>" +
        "<td>" + esc(task ? task.name : entry.taskId) +
          (by ? '<br><span class="muted">⏱ ' + esc(by.name) + "</span>"
              : entry.askedBy ? '<br><span class="muted">asked by ' + esc(entry.askedBy) + "</span>" : "") + "</td>" +
        "<td>" + (entry.running ? '<span class="tag running">running</span>' : "waiting") + "</td>" +
        "<td>" + (entry.dryRun ? "dry run" : "") + "</td>" +
        '<td style="text-align:right; white-space:nowrap">' +
          (entry.running
            ? ""
            : move("top", "⤒", "to the front", i > first) +
              move("up", "↑", "one up", i > first) +
              move("down", "↓", "one down", i < last) +
              move("bottom", "⤓", "to the back", i < last) + " " +
              '<button class="ghost small" data-unqueue="' + esc(entry.requestId) + '">Remove</button>') +
        "</td>" +
      "</tr>"
    );
  });

  const running = !!state.system.queueRunning;
  $("tab-queue").innerHTML =
    '<div class="toolbar">' +
      '<button class="ghost small" id="queue-toggle-2">' + (running ? "Pause the queue" : "Start the queue") + "</button>" +
      '<button class="danger small" data-queue-clear=""' + (waiting ? "" : " disabled") + ">Clear the queue</button>" +
      '<span class="muted">' + (running
        ? "The queue is running: each task starts when the one before it ends."
        : "The queue is paused: nothing in it will start until it is started.") + "</span>" +
    "</div>" +
    (rows.length
      ? "<table><thead><tr><th>#</th><th>Task</th><th>State</th><th></th><th></th></tr></thead><tbody>" +
        rows.join("") + "</tbody></table>"
      : '<p class="empty">The queue is empty. Tasks are added with Queue on a task, or by a schedule.</p>');
}

// The schedules that run a task, said on the task: when, and whether on.
function scheduledLine(task) {
  const mine = state.schedules.filter((s) => s.taskId === task.id);
  if (!mine.length) return "";
  return '<div class="figures">' + mine.map((s) =>
    "<span>⏱ " + esc(whenText(s)) + (s.active ? "" : " (off)") + "</span>").join("") + "</div>";
}

function watchOf(task) {
  return (state.watches || []).find((w) => w.taskId === task.id) || null;
}

// What a watch has seen, since the program started.
function watchedLine(task) {
  const watch = watchOf(task);
  if (!watch) return "";
  return '<div class="figures"><span>👁 runs once its folder has been quiet for ' +
    seconds(watch.quietSeconds) + "</span>" +
    (watch.lastQueued ? "<span>last queued " + esc(when(watch.lastQueued)) + "</span>" : "") +
    (watch.lastChange ? "<span>last change " + esc(when(watch.lastChange)) + "</span>" : "") +
    "</div>";
}

function drawTasks() {
  // A mount is a task too, and is not a transfer: it is shown, and left to
  // the window to change.
  const editable = (task) => ["copy", "move", "sync", "bisync"].includes(task.operation);

  const cards = state.tasks.map((task) => (
    '<div class="card">' +
      '<div class="card-head">' +
        '<button class="name link" data-task-open="' + esc(task.id) + '" title="everything about this task">' +
          esc(task.name) + "</button>" +
        '<span class="muted">' + esc(task.type || (task.isDownload ? "download" : "upload")) +
          (task.operation ? " · " + esc(task.operation) : "") + "</span>" +
        '<div class="card-actions">' +
          '<button class="small" data-run="' + esc(task.id) + '">Run</button>' +
          // A bisync starts as a resync: rclone refuses a pair it has no
          // record of. Asked for by hand, for one run.
          (task.operation === "bisync"
            ? '<button class="ghost small" data-resync="' + esc(task.id) + '" ' +
              'title="rclone bisync --resync: before the first run, and when rclone says so">First run (resync)</button>'
            : "") +
          '<button class="ghost small" data-enqueue="' + esc(task.id) + '">Queue</button>' +
          '<button class="ghost small" data-dry="' + esc(task.id) + '">Dry run</button>' +
          (editable(task)
            ? '<button class="ghost small" data-sched-new="' + esc(task.id) + '">Schedule</button>' +
              '<button class="ghost small" data-edit="' + esc(task.id) + '">Edit</button>'
            : "") +
          // An upload can run itself whenever its folder changes.
          (task.type === "upload" && editable(task)
            ? (watchOf(task)
                ? '<button class="ghost small" data-unwatch="' + esc(task.id) + '" title="stop running it when its folder changes">Watching ✓</button>'
                : '<button class="ghost small" data-watch="' + esc(task.id) + '" title="run it whenever its folder changes, once the folder is quiet">Watch folder</button>')
            : "") +
          '<button class="danger small" data-forget="' + esc(task.id) + '">Delete</button>' +
        "</div>" +
      "</div>" +
      '<div class="path">' + esc(task.source) + " → " + esc(task.dest) + "</div>" +
      scheduledLine(task) +
      watchedLine(task) +
    "</div>"
  ));

  $("tab-tasks").innerHTML =
    '<div class="toolbar">' +
      '<button class="ghost small" data-new-task="upload">New upload task</button>' +
      '<button class="ghost small" data-new-task="download">New download task</button>' +
      '<button class="small" data-new-backup="">New backup…</button>' +
    "</div>" +
    (cards.length ? cards.join("") : '<p class="empty">No saved tasks.</p>');
}

// When a schedule runs, as a person would say it.
function whenText(s) {
  if (s.mode === "cron") return "cron  " + s.cron;
  const all = ["mon", "tue", "wed", "thu", "fri", "sat", "sun"];
  const label = { mon: "Mon", tue: "Tue", wed: "Wed", thu: "Thu", fri: "Fri", sat: "Sat", sun: "Sun" };
  const days = (s.days || []).filter((d) => all.includes(d));
  const key = all.filter((d) => days.includes(d)).join(",");
  const which =
    key === all.join(",") ? "Every day"
    : key === "mon,tue,wed,thu,fri" ? "Mon–Fri"
    : key === "sat,sun" ? "Sat, Sun"
    : all.filter((d) => days.includes(d)).map((d) => label[d]).join(", ") || "No day";
  return which + " at " + (s.time || "");
}

function drawSchedules() {
  const running = !!state.system.schedulerRunning;
  const rows = state.schedules.map((s) => (
    "<tr>" +
      "<td>" + esc(s.name) +
        (s.taskName && s.taskName !== s.name
          ? '<br><span class="muted">' + esc(s.taskName) + "</span>" : "") + "</td>" +
      "<td>" + esc(whenText(s)) +
        '<br><span class="muted">' + (s.runAs === "queue" ? "into the queue" : "run at once") + "</span></td>" +
      "<td>" + (s.active ? "on" : '<span class="muted">off</span>') + "</td>" +
      // What would be next is not next while the whole scheduler is paused.
      "<td>" + (s.active && running ? esc(when(s.nextRun)) : '<span class="muted">—</span>') + "</td>" +
      "<td>" + esc(s.lastStatus || "") +
        (s.lastRun && s.lastRun !== "never" ? '<br><span class="muted">' + esc(s.lastRun) + "</span>" : "") + "</td>" +
      '<td style="text-align:right; white-space:nowrap">' +
        '<button class="ghost small" data-fire="' + esc(s.id) + '">Run now</button> ' +
        '<button class="ghost small" data-sched-switch="' + esc(s.id) + '">' +
          (s.active ? "Switch off" : "Switch on") + "</button> " +
        '<button class="ghost small" data-sched-edit="' + esc(s.id) + '">Edit</button> ' +
        '<button class="danger small" data-sched-drop="' + esc(s.id) + '">Delete</button>' +
      "</td>" +
    "</tr>"
  ));

  $("tab-schedules").innerHTML =
    '<div class="toolbar">' +
      '<button class="ghost small" data-sched-new="">New schedule</button>' +
      '<button class="ghost small" data-scheduler="' + (running ? "pause" : "start") + '">' +
        (running ? "Pause the scheduler" : "Start the scheduler") + "</button>" +
      '<span class="muted">' + (running
        ? "The scheduler is running."
        : "The scheduler is paused: nothing here will start until it is started.") + "</span>" +
    "</div>" +
    (rows.length
      ? "<table><thead><tr><th>Schedule</th><th>When</th><th>State</th><th>Next run</th><th>Last</th><th></th></tr></thead><tbody>" +
        rows.join("") + "</tbody></table>"
      : '<p class="empty">No schedules. Make one here, or with Schedule on a task.</p>');
}

// ---- the schedule form ------------------------------------------------------

const sched = { id: "" };

// Greys the half that is not the one chosen, and leaves both readable: the
// days and the time are kept while a schedule runs by cron, and come back.
function schedRules() {
  const cron = document.querySelector('input[name="sched-mode"]:checked').value === "cron";
  $("sched-daily").classList.toggle("off-part", cron);
  $("sched-cronwrap").classList.toggle("off-part", !cron);
  for (const el of $("sched-daily").querySelectorAll("input")) el.disabled = cron;
  $("sched-cron").disabled = !cron;
}

// `from` is a schedule to change, or what a new one starts with.
function openSchedule(from, title) {
  const tasks = state.tasks.filter((t) => ["copy", "move", "sync", "bisync"].includes(t.operation));
  if (!tasks.length) {
    toast("there are no tasks to schedule — save a transfer as a task first");
    return;
  }
  sched.id = from.id || "";
  $("sched-title").textContent = title;
  $("sched-task").innerHTML = tasks.map((t) =>
    '<option value="' + esc(t.id) + '">' + esc(t.name) + " — " + esc(t.type) + " " + esc(t.operation) + "</option>").join("");
  if (from.taskId) $("sched-task").value = from.taskId;
  $("sched-name").value = from.name || "";

  for (const radio of document.getElementsByName("sched-mode")) {
    radio.checked = radio.value === (from.mode || "daily");
  }
  const days = from.days || ["mon", "tue", "wed", "thu", "fri", "sat", "sun"];
  for (const box of $("sched-daily").querySelectorAll("[data-day]")) {
    box.checked = days.includes(box.dataset.day);
  }
  $("sched-time").value = from.time || "06:30";
  $("sched-cron").value = from.cron || "30 6,18 * * MON-FRI";
  $("sched-runas").value = from.runAs || "now";
  $("sched-active").checked = from.active === undefined ? true : !!from.active;
  $("sched-error").textContent = "";
  schedRules();
  $("schedbox").classList.remove("hidden");
}

$("schedbox").addEventListener("change", (event) => {
  if (event.target.name === "sched-mode") schedRules();
});
$("sched-cancel").addEventListener("click", () => $("schedbox").classList.add("hidden"));
$("sched-form").addEventListener("submit", async (event) => {
  event.preventDefault();
  const body = {
    taskId: $("sched-task").value,
    name: $("sched-name").value,
    mode: document.querySelector('input[name="sched-mode"]:checked').value,
    days: Array.from($("sched-daily").querySelectorAll("[data-day]"))
      .filter((box) => box.checked).map((box) => box.dataset.day),
    time: $("sched-time").value,
    cron: $("sched-cron").value,
    runAs: $("sched-runas").value,
    active: $("sched-active").checked,
  };

  let answer;
  try {
    answer = sched.id
      ? await api("PUT", "/schedules/" + encodeURIComponent(sched.id), body)
      : await api("POST", "/schedules", body);
  } catch (e) {
    $("sched-error").textContent = "could not reach the daemon";
    return;
  }
  if (answer.status >= 400) {
    $("sched-error").textContent = reasonFrom(answer);
    return;
  }
  $("schedbox").classList.add("hidden");
  const next = answer.data.active && answer.data.nextRun
    ? " — next " + when(answer.data.nextRun)
    : answer.data.active ? "" : " — switched off";
  toast("Schedule saved: " + answer.data.name + next +
        (answer.data.active && !state.system.schedulerRunning
          ? ". The scheduler itself is paused." : ""));
  refresh();
});

function duration(row) {
  if (!row.startedAt || !row.finishedAt) return "";
  const took = (new Date(row.finishedAt) - new Date(row.startedAt)) / 1000;
  return isNaN(took) || took < 0 ? "" : seconds(took);
}

// What the history is narrowed to, kept while the page is open.
const historyAsk = { q: "", state: "", kind: "", older: [], end: false };

function historyFilter() {
  return (historyAsk.q ? "&q=" + encodeURIComponent(historyAsk.q) : "") +
    (historyAsk.state ? "&state=" + encodeURIComponent(historyAsk.state) : "") +
    (historyAsk.kind ? "&kind=" + encodeURIComponent(historyAsk.kind) : "");
}

// The newest page comes with every refresh; older pages are kept apart, so
// a refresh does not take back what was scrolled to.
function historyRows() {
  const seen = new Set(state.history.map((r) => r.requestId));
  return state.history.concat(historyAsk.older.filter((r) => !seen.has(r.requestId)));
}

async function historyAgain() {
  historyAsk.older = [];
  historyAsk.end = false;
  const answer = await api("GET", "/history?limit=100" + historyFilter());
  if (answer.status === 200) state.history = answer.data || [];
  drawHistory();
}

async function historyOlder() {
  const rows = historyRows();
  if (!rows.length) return;
  const last = rows[rows.length - 1].startedAt;
  const answer = await api("GET", "/history?limit=100&before=" + encodeURIComponent(last) + historyFilter());
  if (answer.status !== 200) return toast(reasonFrom(answer));
  historyAsk.older = historyAsk.older.concat(answer.data || []);
  historyAsk.end = (answer.data || []).length < 100;
  drawHistory();
}

async function openRun(requestId, fromAddress) {
  if (!fromAddress) setAddress("#/history/" + encodeURIComponent(requestId), true);
  const answer = await api("GET", "/history/" + encodeURIComponent(requestId));
  if (answer.status !== 200) {
    setAddress("#/history", false);
    return toast(reasonFrom(answer));
  }
  const r = answer.data;
  showResult(r.taskName || r.info || r.kind,
    figures([
      ["What", r.info || r.kind],
      ["From", r.source || "—"],
      ["To", r.dest || "—"],
      ["Started by", (r.startedBy || "—") + (r.askedBy ? ", asked by " + r.askedBy : "")],
      ["Began", when(r.startedAt)],
      ["Ended", r.finishedAt ? when(r.finishedAt) : "still going"],
      ["Took", r.durationSeconds !== null ? seconds(r.durationSeconds) : "—"],
      ["How it went", r.state + (r.dryRun ? " (dry run)" : "") + (r.exitCode >= 0 ? " · exit " + r.exitCode : "")],
      ["Moved", bytes(r.bytes) + (r.totalBytes ? " of " + bytes(r.totalBytes) : "") + " · " + r.transfers + " files"],
      ["Errors", String(r.errors)],
    ]) +
    (r.hasLog
      ? '<p><button class="ghost small" data-log="' + esc(r.requestId) + '">Log — the command and what rclone printed</button></p>'
      : '<p class="muted">No log is kept for it.</p>'));
  routedBox = true; // closing this box takes #/history/<id> with it
}

// ---- a task in full ------------------------------------------------------------

// Its settings in words, what runs it, how it went the last times, and the
// command it is -- everything the page knows about it in one place.
async function openTask(id, fromAddress) {
  const task = state.tasks.find((t) => t.id === id);
  if (!task) {
    setAddress("#/tasks", false);
    return toast("there is no such task");
  }
  if (!fromAddress) setAddress("#/tasks/" + encodeURIComponent(id), true);
  showResult(task.name, '<p class="muted">reading…</p>');
  routedBox = true;

  const [runs, preview] = await Promise.all([
    api("GET", "/history?limit=10&task=" + encodeURIComponent(id)).catch(() => null),
    api("POST", "/tasks/preview", task).catch(() => null),
  ]);
  if ($("resultbox").classList.contains("hidden")) return; // closed meanwhile

  const yes = (v) => v === true;
  const what = {
    copy: "Copy: what is new or changed goes over, nothing is deleted",
    move: "Move: what has gone over is deleted from where it was",
    sync: "Sync: the destination is made the same, deleting what the source does not have",
    bisync: "Bisync: both sides kept the same, changes on either carried to the other",
    mount: "Mount",
  }[task.operation] || task.operation;
  const settings = [
    ["What", what],
    ["From", task.source],
    ["To", task.dest],
  ];
  if (task.operation === "sync") settings.push(["Deletes", task.syncTiming + " the transfer"]);
  if (yes(task.skipNewer)) settings.push(["Skips", "files newer on the destination"]);
  if (yes(task.skipExisting)) settings.push(["Skips", "files already on the destination"]);
  if (task.compare && task.compare !== "none") settings.push(["Compares by", task.compare]);
  if (task.transfers) settings.push(["Files at once", String(task.transfers)]);
  if (task.bandwidth) settings.push(["Speed limit", task.bandwidth]);
  if (task.minSize) settings.push(["Smallest file", task.minSize]);
  if (task.minAge || task.maxAge) settings.push(["Age", [task.minAge && "older than " + task.minAge, task.maxAge && "newer than " + task.maxAge].filter(Boolean).join(", ")]);
  if (task.maxDepth) settings.push(["Folder depth", String(task.maxDepth)]);
  if (yes(task.deleteExcluded)) settings.push(["Excluded files", "deleted from the destination"]);
  if (task.included) settings.push(["Only", task.included.split("\n").join(" · ")]);
  if (task.excluded) settings.push(["Never", task.excluded.split("\n").join(" · ")]);
  if (task.extra) settings.push(["Extra options", task.extra]);

  const schedules = state.schedules.filter((s) => s.taskId === id);
  const watch = watchOf(task);
  const rows = runs && runs.status === 200 ? runs.data || [] : [];

  showResult(task.name,
    figures(settings) +
    "<h3>When it runs</h3>" +
    (schedules.length || watch
      ? "<ul>" +
          schedules.map((s) => "<li>⏱ " + esc(s.name) + " — " + esc(whenText(s)) + (s.active ? "" : " (off)") + "</li>").join("") +
          (watch ? "<li>👁 when its folder has been quiet for " + seconds(watch.quietSeconds) + "</li>" : "") +
        "</ul>"
      : '<p class="muted">Only when it is started: no schedule runs it and no folder is watched.</p>') +
    "<h3>The last times it ran</h3>" +
    (rows.length
      ? "<table><thead><tr><th>Started</th><th>Result</th><th>Took</th><th>Bytes</th><th>Asked by</th></tr></thead><tbody>" +
          rows.map((r) =>
            '<tr class="clickable" data-run-open="' + esc(r.requestId) + '">' +
              "<td>" + esc(when(r.startedAt)) + "</td>" +
              '<td><span class="tag ' + esc(r.state) + '">' + esc(r.state) + "</span>" + (r.dryRun ? " (dry run)" : "") + "</td>" +
              "<td>" + esc(duration(r)) + "</td>" +
              "<td>" + bytes(r.bytes) + "</td>" +
              "<td>" + esc(r.askedBy || r.startedBy || "") + "</td>" +
            "</tr>").join("") +
        "</tbody></table>"
      : '<p class="muted">It has not run yet.</p>') +
    "<h3>The command</h3>" +
    '<pre class="command">' + esc(preview && preview.status === 200 ? preview.data.command : "—") + "</pre>" +
    '<p class="card-actions">' +
      '<button class="small" data-run="' + esc(id) + '">Run</button>' +
      '<button class="ghost small" data-enqueue="' + esc(id) + '">Queue</button>' +
      '<button class="ghost small" data-dry="' + esc(id) + '">Dry run</button>' +
      (["copy", "move", "sync", "bisync"].includes(task.operation)
        ? '<button class="ghost small" data-edit="' + esc(id) + '">Edit</button>' : "") +
    "</p>");
  routedBox = true;
}

// A row of a task's last runs opens that run.
$("result-body").addEventListener("click", (event) => {
  if (event.target.closest("button")) return;
  const row = event.target.closest("tr[data-run-open]");
  if (row) openRun(row.dataset.runOpen);
});

// ---- a job in full ----------------------------------------------------------------

// What a mount's script did: the core runs it, the page only shows it.
function scriptReport(script) {
  const how = !script.started ? "waiting for the mount to come up"
    : script.running ? "running"
    : script.error ? "could not run: " + script.error
    : "ended, exit code " + script.exitCode;
  return "<h3>The script</h3>" +
    figures([["File", script.path], ["Now", how]]) +
    '<pre class="command">' + esc((script.output || []).join("\n") || "—") + "</pre>";
}

// When the open job's box was last drawn again from an event.
let jobBoxDrawn = 0;

async function openJob(requestId, fromAddress) {
  const job = state.jobs.find((j) => j.requestId === requestId);
  if (!job) {
    // Gone from the running list: its history row says the rest.
    setAddress("#/jobs", false);
    return openRun(requestId);
  }
  if (!fromAddress) setAddress("#/jobs/" + encodeURIComponent(requestId), true);
  const log = await api("GET", "/jobs/" + encodeURIComponent(requestId) + "/log?tail=40").catch(() => null);
  const s = job.stats || {};
  showResult(job.info || job.kind,
    figures([
      ["What", job.kind + (job.dryRun ? " (dry run)" : "")],
      ["From", job.source || "—"],
      ["To", job.serve ? serveAddress(job) : (job.dest || "—")],
      ["Started", when(job.startedAt) + " by " + (job.startedBy || "?") + (job.askedBy ? ", asked by " + job.askedBy : "")],
      ["Now", job.running ? (s.phase || "running") : job.state],
      ["Moved", s.totalBytes ? bytes(s.bytes) + " of " + bytes(s.totalBytes) + " (" + (s.percent || 0) + "%)" : bytes(s.bytes || 0)],
      ["Files", (s.transfers || 0) + (filesToSend(s) ? " of " + filesToSend(s) : "") +
        (s.totalChecks ? " · " + s.checks + " of " + s.totalChecks + " checked" : "") +
        (s.errors ? " · " + s.errors + " errors" : "")],
      ["Speed", job.running ? bytes(s.speed || 0) + "/s" + (job.bandwidth ? " (limited to " + job.bandwidth + ")" : "") +
        (s.averageSpeed ? " · " + bytes(s.averageSpeed) + "/s on average" : "") : "—"],
    ]) +
    (job.running ? fileBars(s.transferring || []) : "") +
    (job.script ? scriptReport(job.script) : "") +
    "<h3>The command</h3>" +
    '<pre class="command">' + esc(job.command || "") + "</pre>" +
    "<h3>The end of what rclone printed</h3>" +
    '<pre class="command">' + esc(log && log.status === 200 && typeof log.data === "string" ? log.data : "—") + "</pre>" +
    '<p class="card-actions">' +
      '<button class="ghost small" data-log="' + esc(requestId) + '">Whole log</button>' +
      (job.running ? '<button class="danger small" data-stop="' + esc(requestId) + '">' +
        (job.kind === "mount" ? "Unmount" : "Stop") + "</button>" : "") +
    "</p>");
  routedBox = true;
}

function drawHistory() {
  const kinds = ["transfer", "mount", "serve", "stream", "check", "size", "link", "mkdir", "rename", "delete"];
  const tools =
    '<div class="toolbar">' +
      '<input id="history-q" type="search" placeholder="find: a task, a folder, a remote" value="' + esc(historyAsk.q) + '">' +
      '<select id="history-state"><option value="">every result</option>' +
        ["finished", "error", "stopped", "running"].map((s) =>
          '<option value="' + s + '"' + (historyAsk.state === s ? " selected" : "") + ">" + s + "</option>").join("") +
      "</select>" +
      '<select id="history-kind"><option value="">every kind</option>' +
        kinds.map((k) => '<option value="' + k + '"' + (historyAsk.kind === k ? " selected" : "") + ">" + k + "</option>").join("") +
      "</select>" +
    "</div>";
  const rows = historyRows().map((row) => (
    '<tr data-run="' + esc(row.requestId) + '" class="clickable">' +
      "<td>" + esc(when(row.startedAt)) + "</td>" +
      "<td>" + esc(row.taskName || row.kind) + "</td>" +
      "<td>" + esc(row.kind) + (row.dryRun ? " (dry run)" : "") + "</td>" +
      "<td>" + esc(row.startedBy) + "</td>" +
      '<td><span class="tag ' + esc(row.state) + '">' + esc(row.state) + "</span></td>" +
      "<td>" + esc(duration(row)) + "</td>" +
      "<td>" + bytes(row.bytes) + "</td>" +
      '<td style="text-align:right">' +
        '<button class="ghost small" data-log="' + esc(row.requestId) + '">Log</button>' +
      "</td>" +
    "</tr>"
  ));

  const filtered = historyAsk.q || historyAsk.state || historyAsk.kind;
  $("tab-history").innerHTML = tools + (rows.length
    ? "<table><thead><tr><th>Started</th><th>Task</th><th>Kind</th><th>Started by</th><th>Result</th><th>Took</th><th>Bytes</th><th></th></tr></thead><tbody>" +
      rows.join("") + "</tbody></table>" +
      (rows.length >= 100 && !historyAsk.end
        ? '<p><button class="ghost small" data-history-older="">Load older</button></p>' : "")
    : '<p class="empty">' + (filtered ? "Nothing that matches." : "Nothing has run yet.") + "</p>");

  const q = $("history-q");
  let typing = null;
  q.addEventListener("input", () => {
    clearTimeout(typing);
    typing = setTimeout(() => { historyAsk.q = q.value.trim(); historyAgain(); }, 300);
  });
  $("history-state").addEventListener("change", (e) => { historyAsk.state = e.target.value; historyAgain(); });
  $("history-kind").addEventListener("change", (e) => { historyAsk.kind = e.target.value; historyAgain(); });
  // The search box keeps its place when the table is drawn again.
  if (document.activeElement === document.body && historyAsk.q) q.focus();
}

// A run is opened by clicking its row; the Log button on it still opens the
// log, through the click handler every button goes through.
$("tab-history").addEventListener("click", (event) => {
  if (event.target.closest("button, input, select")) return;
  const row = event.target.closest("tr[data-run]");
  if (row) openRun(row.dataset.run);
});

// ---- remotes and their folders -------------------------------------------

// The picture for a kind of remote: the one the window uses, asked for by
// the kind's name. The lighter drawing is for a dark page. A kind there is
// no picture for is answered with the one for "unknown".
function remoteIcon(type) {
  const dark = document.documentElement.getAttribute("data-theme") !== "light";
  const name = String(type || "unknown").toLowerCase().replace(/[^a-z0-9]+/g, "_");
  return at("icons/remote/" + name + (dark ? "_inv" : "") + ".png");
}

function drawRemotes() {
  $("remote-list").innerHTML = state.remotes.length
    ? state.remotes.map((r) => (
        '<button data-remote="' + esc(r.name) + '"' +
          (r.name === browsing.remote ? ' class="on"' : "") + ">" +
          // Hidden if it will not load, rather than shown as a broken frame.
          '<img class="remote-icon" alt="" src="' + esc(remoteIcon(r.type)) +
            '" onerror="this.style.display=\'none\'">' +
          '<span class="remote-text">' +
            esc(r.name) +
            '<span class="type">' + esc(r.type) + "</span>" +
            '<span class="type">' + esc(lastRunLine("↑", r.lastUpload)) + "</span>" +
          "</span>" +
        "</button>"
      )).join("")
    : '<p class="empty">No remotes yet.</p>';
  $("remote-list").innerHTML +=
    '<button type="button" class="new-remote" data-remote-new="">+ New remote</button>';

  $("browser").classList.toggle("hidden", !browsing.remote);
  if (!browsing.remote) return;

  const chosen = state.remotes.find((r) => r.name === browsing.remote);
  $("remote-info").innerHTML = chosen
    ? runDetails("Last upload", chosen.lastUpload) +
      runDetails("Last download", chosen.lastDownload)
    : "";

  drawCrumbs();
  drawListing();
}

// The one line under a remote's name: when it was last uploaded to and how
// long that took. The same line the desktop window puts there, from the same
// row of the history.
function lastRunLine(arrow, run) {
  if (!run) return arrow + " never";
  const started = new Date(run.startedAt);
  let line = arrow + " " + started.toLocaleString(undefined, {
    day: "numeric", month: "short", hour: "2-digit", minute: "2-digit",
  });
  if (run.durationSeconds === null || run.durationSeconds === undefined) {
    return line + " · running";
  }
  line += " · " + seconds(run.durationSeconds);
  // Said only when it did not go well: "finished" on every remote is noise.
  if (run.state !== "finished") line += " · " + run.state;
  // How much went up that time. Left off when nothing did.
  if (run.bytes > 0) line += " · " + bytes(run.bytes);
  return line;
}

// The whole of one run: began, ended, how long, how it went.
function runDetails(heading, run) {
  if (!run) {
    return '<div class="card"><div class="card-head"><span class="name">' +
      esc(heading) + '</span><span class="muted">never</span></div></div>';
  }
  const still = run.durationSeconds === null || run.durationSeconds === undefined;
  return (
    '<div class="card">' +
      '<div class="card-head">' +
        '<span class="name">' + esc(heading) + "</span>" +
        '<span class="tag ' + esc(run.state) + '">' + esc(run.state) + "</span>" +
        '<div class="card-actions">' +
          '<button class="ghost small" data-log="' + esc(run.requestId) + '">Log</button>' +
        "</div>" +
      "</div>" +
      '<div class="path">' + (run.taskName ? esc(run.taskName) + " · " : "") +
        esc(run.source) + " → " + esc(run.dest) + "</div>" +
      '<div class="figures">' +
        "<span>started " + esc(when(run.startedAt)) + "</span>" +
        "<span>" + (still ? "still running" : "finished " + esc(when(run.finishedAt))) + "</span>" +
        (still ? "" : "<span>took " + esc(seconds(run.durationSeconds)) + "</span>") +
        "<span>sent " + bytes(run.bytes) +
          (run.transfers ? " in " + run.transfers + " file(s)" : "") + "</span>" +
      "</div>" +
    "</div>"
  );
}

function drawCrumbs() {
  const parts = browsing.path ? browsing.path.split("/") : [];
  let walked = "";

  const crumbs = ['<button data-go="">' + esc(browsing.remote) + ":</button>"];
  for (const part of parts) {
    walked = walked ? walked + "/" + part : part;
    crumbs.push("<span>/</span>");
    crumbs.push('<button data-go="' + esc(walked) + '">' + esc(part) + "</button>");
  }
  $("crumbs").innerHTML = crumbs.join("");
}

function drawListing() {
  if (browsing.loading) {
    $("listing").innerHTML = '<p class="empty">reading…</p>';
    return;
  }

  if (browsing.error) {
    // The reason, in the place the files would have been. A folder that will
    // not open used to show as an empty list, which reads as "there is
    // nothing here" -- a different thing entirely.
    $("listing").innerHTML =
      '<p class="empty">Could not open this folder.</p>' +
      '<p class="empty error" style="text-align:center">' + esc(browsing.error) + "</p>";
    return;
  }

  if (!browsing.entries.length) {
    $("listing").innerHTML = '<p class="empty">This folder is empty.</p>';
    return;
  }

  // Folders first, then by name, the way every file manager does it.
  const sorted = browsing.entries.slice().sort((a, b) => {
    if (a.isDir !== b.isDir) return a.isDir ? -1 : 1;
    return a.name.localeCompare(b.name);
  });

  browsing.order = sorted.map((e) => e.path);
  const rows = sorted.map((entry) => (
    '<tr data-entry="' + esc(entry.path) + '"' +
      (browsing.picked.has(entry.path) ? ' class="chosen"' : "") + ">" +
      '<td class="pick"><input type="checkbox" data-pick="' + esc(entry.path) + '"' +
        (browsing.picked.has(entry.path) ? " checked" : "") + ' aria-label="choose"></td>' +
      "<td>" +
        (entry.isDir
          ? '<button class="entry-name dir" data-go="' + esc(entry.path) + '">📁 ' + esc(entry.name) + "</button>"
          : '<span class="entry-name file">📄 ' + esc(entry.name) + "</span>") +
      "</td>" +
      "<td>" + (entry.isDir ? "" : bytes(entry.size)) + "</td>" +
      "<td>" + esc(when(entry.modTime)) + "</td>" +
    "</tr>"
  ));

  $("listing").innerHTML =
    '<table><thead><tr><th class="pick"><input type="checkbox" id="pick-all" aria-label="choose all"></th>' +
    "<th>Name</th><th>Size</th><th>Modified</th></tr></thead><tbody>" +
    rows.join("") + "</tbody></table>";
  drawChosen();
}

// What the commands that act on one thing are allowed to do right now.
function drawChosen() {
  // Rows that have gone (deleted, renamed, another folder) are not chosen.
  const there = new Set(browsing.entries.map((e) => e.path));
  for (const path of [...browsing.picked]) if (!there.has(path)) browsing.picked.delete(path);
  if (browsing.chosen && !there.has(browsing.chosen)) browsing.chosen = "";
  if (!browsing.picked.size && browsing.chosen) browsing.picked.add(browsing.chosen);

  const all = pickedEntries();
  const one = all.length === 1 ? all[0] : null;
  // What acts on one thing waits for one; what acts on many takes them all.
  $("remote-rename").disabled = !one;
  $("remote-link").disabled = !one || !can("publicLink");
  $("remote-view").disabled = !one || one.isDir;
  $("remote-download").disabled = !all.length;
  $("remote-download").title = all.length > 1 ? "all " + all.length + " into one folder of the machine the program runs on" : "";
  $("remote-delete").disabled = !all.length;
  $("remote-copy").disabled = !all.length;
  $("remote-move").disabled = !all.length;
  $("remote-chosen").textContent = all.length > 1 ? all.length + " chosen" : one ? one.name : "";
  for (const row of document.querySelectorAll("#listing tbody tr")) {
    const on = browsing.picked.has(row.dataset.entry);
    row.classList.toggle("chosen", on);
    const box = row.querySelector("input[data-pick]");
    if (box) box.checked = on;
  }
  const head = $("pick-all");
  if (head) {
    head.checked = all.length > 0 && all.length === browsing.entries.length;
    head.indeterminate = all.length > 0 && all.length < browsing.entries.length;
  }
}

// A row chosen the way a file manager chooses: alone with a click, added or
// taken out with Ctrl (or Cmd), a run of them with Shift.
function pickRow(path, how) {
  if (how === "range" && browsing.chosen) {
    const from = browsing.order.indexOf(browsing.chosen);
    const to = browsing.order.indexOf(path);
    if (from >= 0 && to >= 0) {
      for (const p of browsing.order.slice(Math.min(from, to), Math.max(from, to) + 1)) browsing.picked.add(p);
      drawChosen();
      return;
    }
  }
  if (how === "toggle") {
    if (browsing.picked.has(path)) {
      browsing.picked.delete(path);
      if (browsing.chosen === path) browsing.chosen = [...browsing.picked].pop() || "";
    } else {
      browsing.picked.add(path);
      browsing.chosen = path;
    }
    drawChosen();
    return;
  }
  // Alone. A second click on the only one chosen lets it go.
  const only = browsing.picked.size === 1 && browsing.picked.has(path);
  browsing.picked.clear();
  browsing.chosen = only ? "" : path;
  if (!only) browsing.picked.add(path);
  drawChosen();
}

// Clicking a row chooses it. Clicking a folder's name still opens it, which
// is handled with the other buttons below and never reaches here.
$("listing").addEventListener("click", (event) => {
  if (event.target.closest("button")) return;
  if (event.target.id === "pick-all") {
    browsing.picked = new Set(event.target.checked ? browsing.order : []);
    browsing.chosen = event.target.checked ? browsing.order[browsing.order.length - 1] || "" : "";
    drawChosen();
    return;
  }
  const row = event.target.closest("tr[data-entry]");
  if (!row) return;
  const box = event.target.closest("input[data-pick]");
  pickRow(row.dataset.entry,
          box || event.ctrlKey || event.metaKey ? "toggle" : event.shiftKey ? "range" : "alone");
});

// ---- the menu on a row ---------------------------------------------------------

// The toolbar's own buttons, run from here, so what a menu item does is what
// the button does -- including whether it may.
function openRowMenu(x, y) {
  const all = pickedEntries();
  if (!all.length) return;
  const one = all.length === 1 ? all[0] : null;
  const item = (button, label) => {
    const b = $(button);
    return b ? '<button type="button" data-menu="' + button + '"' + (b.disabled ? " disabled" : "") + ">" +
      esc(label) + "</button>" : "";
  };
  const menu = $("row-menu");
  menu.innerHTML =
    (one && !one.isDir ? item("remote-view", "View") + item("remote-stream", "Play") : "") +
    (one && one.isDir ? item("remote-serve", "Serve…") + item("remote-mount", "Mount…") : "") +
    item("remote-download", "Download…") +
    "<hr>" +
    item("remote-copy", all.length > 1 ? "Copy " + all.length + " to…" : "Copy to…") +
    item("remote-move", all.length > 1 ? "Move " + all.length + " to…" : "Move to…") +
    item("remote-rename", "Rename…") +
    item("remote-link", "Public link") +
    item("remote-size", "Size") +
    "<hr>" +
    item("remote-delete", all.length > 1 ? "Delete " + all.length + "…" : "Delete…");
  menu.classList.remove("hidden");
  // Kept on the screen, however near its edge the click was.
  const box = menu.getBoundingClientRect();
  menu.style.left = Math.max(4, Math.min(x, window.innerWidth - box.width - 4)) + "px";
  menu.style.top = Math.max(4, Math.min(y, window.innerHeight - box.height - 4)) + "px";
  const first = menu.querySelector("button:not(:disabled)");
  if (first) first.focus();
}

function closeRowMenu() {
  $("row-menu").classList.add("hidden");
  $("card-menu").classList.add("hidden");
}

$("listing").addEventListener("contextmenu", (event) => {
  const row = event.target.closest("tr[data-entry]");
  if (!row) return;
  event.preventDefault();
  // A row not among those chosen is chosen alone, as file managers do.
  if (!browsing.picked.has(row.dataset.entry)) pickRow(row.dataset.entry, "alone");
  if (!browsing.picked.size) pickRow(row.dataset.entry, "alone");
  openRowMenu(event.clientX, event.clientY);
});

$("row-menu").addEventListener("click", (event) => {
  const button = event.target.closest("button[data-menu]");
  if (!button || button.disabled) return;
  closeRowMenu();
  $(button.dataset.menu).click();
});

// A remote's card, right-clicked: what the window's list offers, and the
// remote opened first, so Settings and Info are of the one under the pointer.
$("remote-list").addEventListener("contextmenu", (event) => {
  const card = event.target.closest("button[data-remote], button[data-remote-new]");
  if (!card) return;
  event.preventDefault();
  const name = card.dataset.remote;
  const menu = $("card-menu");
  menu.dataset.remote = name || "";
  menu.innerHTML = (name
    ? '<button type="button" data-card="open">Open</button>' +
      '<button type="button" data-card="settings">Settings…</button>' +
      '<button type="button" data-card="info">Info</button><hr>'
    : "") +
    '<button type="button" data-card="new">New remote…</button>';
  menu.classList.remove("hidden");
  const box = menu.getBoundingClientRect();
  menu.style.left = Math.max(4, Math.min(event.clientX, window.innerWidth - box.width - 4)) + "px";
  menu.style.top = Math.max(4, Math.min(event.clientY, window.innerHeight - box.height - 4)) + "px";
  menu.querySelector("button").focus();
});

$("card-menu").addEventListener("click", async (event) => {
  const item = event.target.closest("button[data-card]");
  if (!item) return;
  const name = $("card-menu").dataset.remote;
  closeRowMenu();
  if (item.dataset.card === "new") {
    document.querySelector("[data-remote-new]").click();
    return;
  }
  // Opening it sets the remote before its first wait: what follows is of it.
  if (browsing.remote !== name || item.dataset.card === "open") browse(name, "");
  if (item.dataset.card === "settings") $("remote-settings").click();
  if (item.dataset.card === "info") $("remote-about").click();
});

// The toolbar's menus: one open at a time, shut by what is chosen in it, by
// a click anywhere else, and by Escape.
function closeToolMenus(except) {
  for (const menu of document.querySelectorAll(".tool-menu")) {
    if (menu !== except) menu.classList.add("hidden");
  }
}
for (const opener of document.querySelectorAll(".tool-open")) {
  opener.addEventListener("click", () => {
    const menu = opener.nextElementSibling;
    closeToolMenus(menu);
    menu.classList.toggle("hidden");
    // Kept on the screen: opened to the left when there is no room right.
    menu.classList.remove("to-left");
    if (!menu.classList.contains("hidden") && menu.getBoundingClientRect().right > window.innerWidth - 4) {
      menu.classList.add("to-left");
    }
  });
}
for (const menu of document.querySelectorAll(".tool-menu")) {
  menu.addEventListener("click", (event) => {
    if (event.target.closest("button")) menu.classList.add("hidden");
  });
}

document.addEventListener("mousedown", (event) => {
  if (!event.target.closest("#row-menu, #card-menu")) closeRowMenu();
  if (!event.target.closest(".tool-group")) closeToolMenus();
});
document.addEventListener("keydown", (event) => {
  if (event.key === "Escape") {
    closeRowMenu();
    closeToolMenus();
  }
});
window.addEventListener("scroll", closeRowMenu, true);

// A file opens in the viewer when double-clicked.
$("listing").addEventListener("dblclick", (event) => {
  if (event.target.closest("button")) return;
  const row = event.target.closest("tr[data-entry]");
  const entry = row && browsing.entries.find((e) => e.path === row.dataset.entry);
  if (!entry || entry.isDir) return;
  browsing.picked = new Set([entry.path]);
  browsing.chosen = entry.path;
  drawChosen();
  viewFile(entry);
});

// What the backend of the remote being browsed can do. Unknown is "yes":
// a slow or failed question never hides a button that works -- the window's
// rule.
const capabilities = {};

function can(feature) {
  const caps = capabilities[browsing.remote];
  return !caps || !caps.known || caps[feature] !== false;
}

// How full a remote is, asked once while the page is open and shown beside
// the path. Nothing at all for a backend that cannot say.
const quotas = {};

// Each answer is a run of "rclone about", and a row in the history: kept
// for ten minutes in this tab, so opening the page again does not ask again.
async function readQuota(remote) {
  const key = "rb.quota." + remote;
  if (quotas[remote] === undefined) {
    try {
      const kept = JSON.parse(sessionStorage.getItem(key) || "null");
      if (kept && Date.now() - kept.at < 10 * 60 * 1000) quotas[remote] = kept.data;
    } catch (e) { /* nothing kept */ }
  }
  if (quotas[remote] === undefined) {
    quotas[remote] = null; // being asked
    const answer = await api("GET", "/remotes/" + encodeURIComponent(remote) + "/about").catch(() => null);
    quotas[remote] = answer && answer.status === 200 ? answer.data : false;
    try { sessionStorage.setItem(key, JSON.stringify({ at: Date.now(), data: quotas[remote] })); } catch (e) { /* private window */ }
  }
  if (remote === browsing.remote) drawQuota();
}

function drawQuota() {
  const box = $("remote-quota");
  const q = quotas[browsing.remote];
  if (!q || (typeof q.used !== "number" && typeof q.free !== "number")) {
    box.innerHTML = "";
    return;
  }
  const total = typeof q.total === "number" ? q.total
    : typeof q.used === "number" && typeof q.free === "number" ? q.used + q.free : 0;
  const share = total > 0 && typeof q.used === "number" ? Math.min(100, (q.used / total) * 100) : -1;
  box.innerHTML =
    (share >= 0 ? '<span class="bar" title="' + share.toFixed(0) + '% used"><span style="width:' + share.toFixed(1) + '%"></span></span>' : "") +
    "<span>" + (typeof q.used === "number" ? bytes(q.used) + " used" : "") +
      (total ? " of " + bytes(total) : "") +
      (typeof q.free === "number" ? " · " + bytes(q.free) + " free" : "") + "</span>";
}

async function readCapabilities(remote) {
  if (capabilities[remote]) return;
  capabilities[remote] = { known: false };
  const answer = await api("GET", "/remotes/" + encodeURIComponent(remote) + "/capabilities").catch(() => null);
  if (answer && answer.status === 200) capabilities[remote] = answer.data;
  if (remote === browsing.remote) drawCapabilities();
}

// The buttons that hang on the backend, said why when they are off.
function drawCapabilities() {
  const rule = (id, feature, why) => {
    const button = $(id);
    if (!button) return;
    const ok = can(feature);
    if (id !== "remote-link") button.disabled = !ok; // Link also needs a file chosen
    button.title = ok ? "" : why;
  };
  rule("remote-about", "about", "this backend does not report storage usage");
  rule("remote-cleanup", "cleanUp", "this backend has nothing to clean up");
  rule("remote-dedupe", "duplicateFiles", "this backend cannot hold duplicate files, so there is nothing to deduplicate");
  rule("remote-link", "publicLink", "public links are not supported by this backend");
  const caps = capabilities[browsing.remote];
  $("remote-check").title = caps && caps.known && !(caps.hashes || []).length
    ? "this backend gives no hashes, so only sizes can be compared" : "";
  drawChosen();
}

async function browse(remote, path, fromAddress) {
  const another = remote !== browsing.remote;
  browsing.remote = remote;
  // A folder opened is a step Back returns to -- unless it was the address
  // that asked for it.
  if (!fromAddress) {
    const was = browsing.path;
    browsing.path = path || "";
    setAddress(remotesAddress(), true);
    browsing.path = was;
  }
  // Drawn for this remote at once -- from what is known of it, or as "yes"
  // until it is -- not left as the last remote's.
  if (another) {
    drawCapabilities();
    readCapabilities(remote);
    drawQuota();
    if (can("about")) readQuota(remote);
  }
  browsing.path = path || "";
  browsing.chosen = "";
  browsing.picked = new Set();
  browsing.entries = [];
  browsing.error = "";
  browsing.loading = true;
  drawRemotes();

  const answer = await api(
    "GET",
    "/remotes/" + encodeURIComponent(remote) + "/ls?path=" +
      encodeURIComponent(browsing.path));

  browsing.loading = false;
  if (answer.status !== 200) {
    browsing.error = reasonFrom(answer);
  } else {
    browsing.entries = answer.data.entries || [];
    if (answer.data.truncated) {
      toast("this folder has more entries than were sent");
    }
  }
  drawRemotes();
}

// ---- doing things to a remote's files ------------------------------------
//
// The same commands the desktop window has on a remote's tab, arriving here
// one at a time as each is moved into the core. See docs/WEB-API-PLAN.md.

$("remote-refresh").addEventListener("click", () =>
  browse(browsing.remote, browsing.path));

$("remote-mkdir").addEventListener("click", async () => {
  const where = browsing.remote + ":" + browsing.path;
  const name = await askText("Create folder in " + where);
  if (name === null || !name.trim()) return;

  // Answered when rclone has finished, so the listing read straight after
  // has the new folder in it -- or the reason there is none.
  const made = await command(
    "POST", "/remotes/" + encodeURIComponent(browsing.remote) + "/mkdir",
    { path: browsing.path, name: name });
  if (made) browse(browsing.remote, browsing.path);
});

$("remote-rename").addEventListener("click", async () => {
  const entry = browsing.entries.find((e) => e.path === browsing.chosen);
  if (!entry) return;

  const name = await askText("New name for " + entry.name, entry.name);
  if (name === null || !name.trim() || name.trim() === entry.name) return;

  const renamed = await command(
    "POST", "/remotes/" + encodeURIComponent(browsing.remote) + "/rename",
    { path: entry.path, name: name });
  if (renamed) browse(browsing.remote, browsing.path);
});

$("remote-delete").addEventListener("click", async () => {
  const all = pickedEntries();
  if (all.length > 1) return deleteMany(all);
  const entry = all[0];
  if (!entry) return;

  // Says exactly what will go, and that a folder takes its contents with it.
  // There is no undo, so the question names the thing rather than asking
  // "are you sure?" about something the reader has to remember.
  const what = browsing.remote + ":" + entry.path;
  const question = entry.isDir
    ? "Delete the folder\n\n" + what + "\n\nand everything inside it? This cannot be undone."
    : "Delete the file\n\n" + what + "\n\n? This cannot be undone.";
  if (!await askYes(question)) return;

  const gone = await command(
    "POST", "/remotes/" + encodeURIComponent(browsing.remote) + "/delete",
    { path: entry.path, isDir: entry.isDir });
  if (gone) browse(browsing.remote, browsing.path);
});

// Several at once: one question naming them, then one after another, so a
// failure says which -- and what went before it is gone.
async function deleteMany(all) {
  const folders = all.filter((e) => e.isDir).length;
  const names = all.slice(0, 12).map((e) => "  " + e.name + (e.isDir ? "/" : "")).join("\n") +
    (all.length > 12 ? "\n  … and " + (all.length - 12) + " more" : "");
  if (!await askYes("Delete " + all.length + " items from " + browsing.remote + ":" + browsing.path + "?\n\n" +
                    names + (folders ? "\n\nThe folders go with everything inside them." : "") +
                    "\n\nThis cannot be undone.")) return;
  let done = 0;
  for (const entry of all) {
    let answer;
    try {
      answer = await api("POST", remoteUrl("delete"), { path: entry.path, isDir: entry.isDir });
    } catch (e) {
      answer = null;
    }
    if (!answer || answer.status >= 400) {
      toast("stopped at " + entry.name + ": " + (answer ? reasonFrom(answer) : "could not reach the daemon") +
            (done ? " — " + done + " deleted before it" : ""));
      return browse(browsing.remote, browsing.path);
    }
    done += 1;
  }
  toast(done + " deleted");
  browse(browsing.remote, browsing.path);
}

// ---- asking rclone about a remote ----------------------------------------
//
// Size, Info and Tree change nothing. They take as long as rclone takes, so
// the box opens straight away saying what is being asked, and is filled in
// when the answer comes -- or says why there is none.

function showResult(title, html) {
  // Any other box is not a run's, and its address is the tab's.
  routedBox = false;
  $("result-title").textContent = title;
  $("result-body").innerHTML = html;
  $("resultbox").classList.remove("hidden");
}

// Emptied as well as hidden: a film left in a hidden box goes on playing.
function closeResult() {
  // A question still being asked is dropped with its box: rclone is stopped.
  if (asking) {
    asking.abort();
    asking = null;
  }
  $("resultbox").classList.add("hidden");
  $("result-body").innerHTML = "";
  forgetViewed();
  if (routedBox) {
    routedBox = false;
    const detail = /^#\/(history|tasks|jobs)\/./.exec(location.hash);
    if (detail) setAddress("#/" + detail[1], false);
  }
}

// ---- looking at a file ------------------------------------------------------

// The address of what the viewer is showing, let go when it closes: until
// then the browser keeps the whole file in memory.
let viewedUrl = "";
function forgetViewed() {
  if (viewedUrl) URL.revokeObjectURL(viewedUrl);
  viewedUrl = "";
}

// Fetched with the token like everything else -- an <img> or a frame could
// not send it -- and shown from memory. The daemon answers with bytes and
// says how they may be shown; a page from a remote is never shown as a page,
// because inside this one it would be this one.
async function viewFile(entry) {
  const title = browsing.remote + ":" + entry.path;
  showResult(title, '<p class="muted">reading ' + esc(entry.name) + "…</p>");
  forgetViewed();
  let response;
  try {
    response = await fetch(at("api/v1" + remoteUrl("cat")) + "?path=" + encodeURIComponent(entry.path),
                           { headers: secret ? { Authorization: "Bearer " + secret } : {} });
  } catch (e) {
    showResult(title, '<p class="error">could not reach the daemon</p>');
    return;
  }
  if (response.status !== 200) {
    let reason = "rclone could not read it";
    try { reason = (await response.json()).error || reason; } catch (e) { /* not JSON */ }
    showResult(title, '<p class="error">' + esc(reason) + "</p>");
    return;
  }
  const view = response.headers.get("X-Rb-View") || "";
  const type = response.headers.get("X-Rb-Type") || "text/plain";
  const truncated = response.headers.get("X-Rb-Truncated") === "true";
  const data = await response.arrayBuffer();
  if ($("resultbox").classList.contains("hidden")) return; // closed while reading

  const asText = (note) => {
    const text = new TextDecoder("utf-8").decode(data);
    showResult(title,
      (note ? '<p class="muted">' + esc(note) + "</p>" : "") +
      (truncated ? '<p class="muted">The first ' + bytes(data.byteLength) + " of " +
        bytes(entry.size) + " — Download it for the rest.</p>" : "") +
      '<pre class="viewer-text">' + esc(text) + "</pre>");
  };

  if ((view === "image" || view === "pdf") && truncated) {
    showResult(title, '<p class="muted">Too large to show here (' + bytes(entry.size) +
      "). Download it to open it.</p>");
    return;
  }
  if (view === "image") {
    viewedUrl = URL.createObjectURL(new Blob([data], { type: type }));
    showResult(title, '<img class="viewer-image" alt="" src="' + viewedUrl + '">');
    return;
  }
  if (view === "pdf") {
    viewedUrl = URL.createObjectURL(new Blob([data], { type: "application/pdf" }));
    showResult(title, '<iframe class="viewer-pdf" title="' + esc(entry.name) + '" src="' + viewedUrl + '"></iframe>');
    return;
  }
  if (view === "text") {
    asText("");
    return;
  }
  if (view === "media") {
    showResult(title, '<p class="muted">A film or a song is played rather than shown.</p>' +
      '<p><button id="viewer-play" class="small">Play it</button></p>');
    $("viewer-play").addEventListener("click", () => {
      closeResult();
      $("remote-stream").click();
    });
    return;
  }
  showResult(title, '<p class="muted">This is not a kind of file this page can show.</p>' +
    '<p><button id="viewer-as-text" class="ghost small">Show it as text anyway</button></p>');
  $("viewer-as-text").addEventListener("click", () => asText("Shown as text, whatever it is."));
}

$("remote-view").addEventListener("click", () => {
  const entry = browsing.entries.find((e) => e.path === browsing.chosen);
  if (entry && !entry.isDir) viewFile(entry);
});
$("result-close").addEventListener("click", closeResult);

function figures(rows) {
  return "<dl>" + rows.map((r) =>
    "<dt>" + esc(r[0]) + "</dt><dd>" + esc(r[1]) + "</dd>").join("") + "</dl>";
}

// What a question is about: the chosen row if there is one, otherwise the
// folder being looked at.
function subject() {
  const entry = browsing.entries.find((e) => e.path === browsing.chosen);
  return entry ? entry.path : browsing.path;
}

// The question being waited for, so Cancel and closing the box can drop it.
let asking = null;

// Not "ask": that is the page's own question box, and a second function
// of the same name replaces it everywhere -- every confirm on the page
// then asked rclone about "[object Object]" instead.
async function askRclone(question, title, path, draw) {
  if (asking) asking.abort();
  const mine = new AbortController();
  asking = mine;
  showResult(title, '<p class="muted">asking rclone… <button type="button" class="ghost small" ' +
    'data-ask-cancel="">Cancel</button></p>');
  let answer;
  try {
    answer = await api(
      "GET", "/remotes/" + encodeURIComponent(browsing.remote) + "/" + question +
        (path === null ? "" : "?path=" + encodeURIComponent(path)), undefined, mine.signal);
  } catch (e) {
    if (asking === mine) asking = null;
    // Taken back: the box is already closed, or says so.
    if (mine.signal.aborted) return;
    showResult(title, '<p class="error">could not reach the daemon</p>');
    return;
  }
  if (asking === mine) asking = null;
  if (mine.signal.aborted) return;
  if (answer.status !== 200) {
    // rclone's own words. A backend that cannot report its quota says so
    // here, which is an answer and not a fault.
    showResult(title, '<pre class="error">' + esc(reasonFrom(answer)) + "</pre>");
    return;
  }
  showResult(title, draw(answer.data));
}

$("remote-size").addEventListener("click", () => {
  const several = pickedEntries();
  if (several.length > 1) return sizeOfMany(several);
  const path = subject();
  askRclone("size", "Size of " + browsing.remote + ":" + path, path, (d) =>
    figures([
      ["Files", String(d.count)],
      ["Total", bytes(d.bytes) + "  (" + d.bytes + " bytes)"],
    ].concat(d.sizeless ? [["Of unknown size", String(d.sizeless)]] : [])));
});

// Several chosen: each asked in turn, and added up -- what the window's Size
// does for a selection. Cancel or closing the box stops it.
async function sizeOfMany(all) {
  const title = "Size of " + all.length + " items in " + browsing.remote + ":" + browsing.path;
  if (asking) asking.abort();
  const mine = new AbortController();
  asking = mine;
  const rows = [];
  let files = 0;
  let total = 0;
  const draw = (still) => showResult(title,
    figures([["Files", String(files)], ["Total", bytes(total) + "  (" + total + " bytes)"]]) +
    "<table><tbody>" + rows.join("") + "</tbody></table>" +
    (still ? '<p class="muted">asking rclone… ' + still + ' <button type="button" class="ghost small" data-ask-cancel="">Cancel</button></p>' : ""));
  for (const entry of all) {
    draw(entry.name);
    const answer = await api("GET", remoteUrl("size") + "?path=" + encodeURIComponent(entry.path),
                             undefined, mine.signal).catch(() => null);
    if (mine.signal.aborted) return;
    if (!answer || answer.status !== 200) {
      rows.push("<tr><td>" + esc(entry.name) + '</td><td class="error" colspan="2">' +
        esc(answer ? reasonFrom(answer) : "could not reach the daemon") + "</td></tr>");
      continue;
    }
    files += answer.data.count || 0;
    total += answer.data.bytes || 0;
    rows.push("<tr><td>" + esc(entry.name) + (entry.isDir ? "/" : "") + "</td><td>" +
      (answer.data.count || 0) + " files</td><td>" + bytes(answer.data.bytes || 0) + "</td></tr>");
  }
  if (asking === mine) asking = null;
  draw("");
}

$("remote-tree").addEventListener("click", () => {
  const path = subject();
  askRclone("tree", "Folders under " + browsing.remote + ":" + path, path, (d) =>
    "<pre>" + esc(d.output) + "</pre>" +
    (d.truncated ? '<p class="muted">There is more than is shown.</p>' : ""));
});

$("remote-about").addEventListener("click", () => {
  askRclone("about", "About " + browsing.remote + ":", null, (d) => {
    const rows = [];
    // Only what the backend reported. Not every one knows all of these, and
    // a missing figure is not a zero.
    for (const [key, label] of [["total", "Total"], ["used", "Used"],
                                ["free", "Free"], ["trashed", "In the trash"],
                                ["other", "Other"]]) {
      if (typeof d[key] === "number") rows.push([label, bytes(d[key])]);
    }
    if (typeof d.objects === "number") rows.push(["Objects", String(d.objects)]);
    return rows.length ? figures(rows)
                       : '<p class="muted">This backend reported nothing.</p>';
  });
});

// ---- choosing a folder ----------------------------------------------------
//
// One chooser for everything that needs a destination. It walks a remote's
// folders the way the listing does, with the same request, and resolves with
// the place chosen or with null when it is closed.

// `local` is the other kind of place: the machine the program runs on. Then
// `files` says whether a file may be chosen as well as a folder, and
// `chosen` is the file that was.
const picking = { remote: "", path: "", done: null, local: false, files: false, chosen: null };

async function pickLoadLocal() {
  $("pick-error").textContent = "";
  $("pick-list").innerHTML = "<p>reading…</p>";
  picking.chosen = null;

  // The path on this machine, a piece at a time. An empty path is the list
  // of places to start from.
  const crumbs = ['<button data-pick="">This machine</button>'];
  if (picking.path) {
    crumbs.push("<span>›</span>");
    crumbs.push("<span>" + esc(picking.path) + "</span>");
  }
  $("pick-crumbs").innerHTML = crumbs.join("");

  let answer;
  try {
    answer = await api("GET", "/local/ls?path=" + encodeURIComponent(picking.path));
  } catch (e) {
    $("pick-list").innerHTML = "<p>could not reach the daemon</p>";
    return;
  }
  if (answer.status !== 200) {
    $("pick-list").innerHTML = "<p>" + esc(reasonFrom(answer)) + "</p>";
    return;
  }
  if (answer.data.path) picking.path = answer.data.path;

  // A way back up, unless this is already where the looking starts.
  const up = picking.path
    ? picking.path.replace(/[\\/]+$/, "").replace(/[\\/][^\\/]*$/, "")
    : null;
  const rows = [];
  if (picking.path) {
    rows.push('<button data-pick="' + esc(up && up !== picking.path ? up : "") + '">↑ up</button>');
  }
  for (const e of answer.data.entries || []) {
    if (e.isDir) {
      rows.push('<button data-pick="' + esc(e.path) + '">📁 ' + esc(e.name) + "</button>");
    } else if (picking.files) {
      rows.push('<button data-pick-file="' + esc(e.path) + '">📄 ' + esc(e.name) +
                ' <span class="muted">' + bytes(e.size) + "</span></button>");
    }
  }
  $("pick-list").innerHTML = rows.length
    ? rows.join("")
    : "<p>Nothing in here.</p>";

  // In a container this is the line: what was mounted in, and nothing else.
  $("pick-error").textContent = "";
  if (!picking.path && answer.data.restricted) {
    $("pick-error").textContent = "";
  }
}

async function pickLoad() {
  if (picking.local) return pickLoadLocal();

  $("pick-error").textContent = "";
  $("pick-list").innerHTML = "<p>reading…</p>";

  const parts = picking.path ? picking.path.split("/") : [];
  let walked = "";
  const crumbs = ['<button data-pick="">' + esc(picking.remote) + ":</button>"];
  for (const part of parts) {
    walked = walked ? walked + "/" + part : part;
    crumbs.push("<span>/</span>");
    crumbs.push('<button data-pick="' + esc(walked) + '">' + esc(part) + "</button>");
  }
  $("pick-crumbs").innerHTML = crumbs.join("");

  let answer;
  try {
    answer = await api("GET", "/remotes/" + encodeURIComponent(picking.remote) +
                       "/ls?path=" + encodeURIComponent(picking.path));
  } catch (e) {
    $("pick-list").innerHTML = "<p>could not reach the daemon</p>";
    return;
  }
  if (answer.status !== 200) {
    // The reason, where the folders would have been.
    $("pick-list").innerHTML = "<p>" + esc(reasonFrom(answer)) + "</p>";
    return;
  }

  const folders = (answer.data.entries || []).filter((e) => e.isDir)
    .sort((a, b) => a.name.localeCompare(b.name));
  $("pick-list").innerHTML = folders.length
    ? folders.map((f) =>
        '<button data-pick="' + esc(f.path) + '">📁 ' + esc(f.name) + "</button>").join("")
    : "<p>No folders in here. This folder can still be chosen.</p>";
}

// Choosing a place on the machine the program runs on. With `files` a file
// may be chosen too, which is what an upload needs.
function pickLocal(title, action, files) {
  picking.local = true;
  picking.files = !!files;
  picking.chosen = null;
  picking.path = "";

  $("pick-title").textContent = title;
  $("pick-ok").textContent = action;
  $("pick-dry").checked = false;
  $("pick-remote").parentElement.classList.add("hidden");
  $("pickbox").classList.remove("hidden");
  pickLoad();

  return new Promise((resolve) => { picking.done = resolve; });
}

// `copying`: { move } when the place is for a copy or a move, which then
// has the window's copy options under More.
function pickFolder(title, action, remote, path, copying, allowLocal) {
  $("pick-more").classList.toggle("hidden", !copying);
  if (copying) {
    $("pick-more").open = false;
    for (const id of ["pick-empty", "pick-remove", "pick-notraverse"]) $(id).checked = false;
    $("pick-filters").value = "";
    $("pick-extra").value = "";
    $("pick-remove-wrap").classList.toggle("hidden", !copying.move);
  }
  picking.local = false;
  picking.files = false;
  picking.chosen = null;
  $("pick-remote").parentElement.classList.remove("hidden");
  picking.remote = remote;
  picking.path = path || "";

  $("pick-title").textContent = title;
  $("pick-ok").textContent = action;
  $("pick-dry").checked = false;
  $("pick-remote").innerHTML = state.remotes.map((r) =>
    '<option value="' + esc(r.name) + '"' + (r.name === remote ? " selected" : "") +
    ">" + esc(r.name) + " (" + esc(r.type) + ")</option>").join("") +
    // A folder of the machine the program runs on, where that makes sense.
    (allowLocal ? '<option value=":local">This machine (where the program runs)</option>' : "");
  $("pickbox").classList.remove("hidden");
  pickLoad();

  return new Promise((resolve) => { picking.done = resolve; });
}

function pickClose(result) {
  $("pickbox").classList.add("hidden");
  if (picking.done) picking.done(result);
  picking.done = null;
}

$("pick-remote").addEventListener("change", () => {
  const value = $("pick-remote").value;
  picking.local = value === ":local";
  if (!picking.local) picking.remote = value;
  picking.path = "";
  pickLoad();
});
$("pickbox").addEventListener("click", (event) => {
  const file = event.target.closest("button[data-pick-file]");
  if (file) {
    // A file is chosen, not entered: it is marked, and the button below
    // then means this file rather than the folder it is in.
    event.stopPropagation();
    picking.chosen = file.dataset.pickFile;
    for (const b of $("pick-list").querySelectorAll("button")) {
      b.classList.toggle("on", b === file);
    }
    return;
  }

  const button = event.target.closest("button[data-pick]");
  if (!button) return;
  event.stopPropagation();
  picking.path = button.dataset.pick;
  pickLoad();
});
$("pick-cancel").addEventListener("click", () => pickClose(null));
$("pick-ok").addEventListener("click", () => {
  if (picking.local) {
    const path = picking.chosen || picking.path;
    if (!path) {
      $("pick-error").textContent = "choose a folder first";
      return;
    }
    pickClose({ local: true, path: path, isFile: !!picking.chosen, dryRun: $("pick-dry").checked });
    return;
  }
  pickClose({
    remote: picking.remote, path: picking.path, dryRun: $("pick-dry").checked,
    more: $("pick-more").classList.contains("hidden") ? {} : {
      emptyFolders: $("pick-empty").checked,
      removeEmptyFolders: $("pick-remove").checked,
      noTraverse: $("pick-notraverse").checked,
      filters: $("pick-filters").value.split("\n").map((l) => l.trim()).filter(Boolean),
      extra: $("pick-extra").value,
    },
  });
});

// ---- the API, described -------------------------------------------------------
//
// Drawn from the description the daemon serves, which is made from the list
// every request is checked against -- so this tab cannot show a route the
// daemon does not have, or miss one it does.

let apiSpec = null;

async function drawApi() {
  const box = $("tab-api");
  if (!apiSpec) {
    box.innerHTML = "<p>reading…</p>";
    try {
      const answer = await api("GET", "/openapi.json");
      if (answer.status !== 200) throw new Error(reasonFrom(answer));
      apiSpec = answer.data;
    } catch (e) {
      box.innerHTML = '<p class="error">could not read the description: ' + esc(String(e.message || e)) + "</p>";
      return;
    }
  }

  // Grouped by section, in the order the daemon lists them.
  const sections = new Map();
  for (const [path, item] of Object.entries(apiSpec.paths || {})) {
    for (const [method, op] of Object.entries(item)) {
      const tag = (op.tags || ["Other"])[0];
      if (!sections.has(tag)) sections.set(tag, []);
      sections.get(tag).push({ path, method: method.toUpperCase(), op });
    }
  }

  const origin = location.origin + BASE.replace(/\/$/, "");
  const parts = [
    '<div class="api-head">' +
      "<p>Everything the page does, another program can do the same way. " +
      "Every route but the ones marked <b>open</b> needs " +
      "<code>Authorization: Bearer &lt;token or session&gt;</code>. The token " +
      "is printed when the daemon starts and kept in its settings; a session " +
      "comes from <code>POST /api/v1/login</code>.</p>" +
      '<p><a href="' + esc(at("api/v1/openapi.json")) + '" target="_blank" rel="noopener">openapi.json</a> ' +
      '<span class="muted">— OpenAPI ' + esc(apiSpec.openapi || "") +
      ", for Swagger, Postman, a generated client · " + esc(origin) + "</span></p>" +
      '<div id="api-keys" class="api-keys"></div>' +
      '<div id="api-hooks" class="api-keys"></div>' +
      '<input id="api-filter" type="text" placeholder="filter: tasks, schedule, stream…" autocomplete="off">' +
    "</div>",
  ];

  for (const [tag, ops] of sections) {
    parts.push('<h3 class="api-section" data-api-section>' + esc(tag) + "</h3>");
    for (const { path, method, op } of ops) {
      const params = (op.parameters || []).filter((p) => p.in === "query");
      const body = op.requestBody && op.requestBody.content &&
        op.requestBody.content["application/json"] &&
        op.requestBody.content["application/json"].example;
      const answers = Object.entries(op.responses || {});
      // Only what can be asked safely and without filling anything in.
      const tryable = method === "GET" && !path.includes("{") &&
        path.startsWith("/api/v1/") && path !== "/api/v1/events";

      parts.push(
        '<details class="api-op" data-api-text="' +
          esc((method + " " + path + " " + op.summary + " " + tag).toLowerCase()) + '">' +
          "<summary>" +
            '<span class="verb ' + method.toLowerCase() + '">' + method + "</span>" +
            "<code>" + esc(path) + "</code>" +
            '<span class="api-summary">' + esc(op.summary || "") + "</span>" +
            (op.security && !op.security.length
              ? '<span class="tag">open</span>'
              : '<span class="tag scope">' + esc(op["x-scope"] || "") + "</span>") +
          "</summary>" +
          (op.description ? "<p>" + esc(op.description) + "</p>" : "") +
          (params.length
            ? "<dl>" + params.map((p) =>
                "<dt><code>" + esc(p.name) + "</code></dt><dd>" + esc(p.description || "") + "</dd>").join("") + "</dl>"
            : "") +
          (body ? '<p class="muted">Body</p><pre class="command">' + esc(JSON.stringify(body, null, 2)) + "</pre>" : "") +
          "<dl>" + answers.map(([code, r]) =>
            "<dt><code>" + esc(code) + "</code></dt><dd>" + esc(r.description || "") + "</dd>").join("") + "</dl>" +
          (tryable
            ? '<p><button type="button" class="ghost small" data-api-try="' + esc(path.slice(7)) + '">Try it</button></p>' +
              '<pre class="command hidden" data-api-out="' + esc(path.slice(7)) + '"></pre>'
            : "") +
        "</details>");
    }
  }
  box.innerHTML = parts.join("");
  drawKeys();
  drawHooks();

  $("api-filter").addEventListener("input", () => {
    const words = $("api-filter").value.toLowerCase().split(/\s+/).filter(Boolean);
    for (const op of box.querySelectorAll(".api-op")) {
      op.classList.toggle("hidden", !words.every((w) => op.dataset.apiText.includes(w)));
    }
    for (const h of box.querySelectorAll("[data-api-section]")) {
      let next = h.nextElementSibling;
      let any = false;
      while (next && next.classList.contains("api-op")) {
        any = any || !next.classList.contains("hidden");
        next = next.nextElementSibling;
      }
      h.classList.toggle("hidden", !any);
    }
  });
}

// ---- keys for other programs ---------------------------------------------------

async function drawKeys(made) {
  const box = $("api-keys");
  if (!box) return;
  let answer;
  try {
    answer = await api("GET", "/keys");
  } catch (e) {
    return;
  }
  if (answer.status === 403) {
    box.innerHTML = '<p class="muted">Keys are managed by an administrator.</p>';
    return;
  }
  if (answer.status !== 200) return;

  const rows = (answer.data || []).map((k) =>
    "<tr><td>" + esc(k.name) + '</td><td><span class="tag scope">' + esc(k.scope) + "</span></td>" +
    "<td>" + esc(when(k.created)) + "</td>" +
    "<td>" + (k.lastUsed ? esc(when(k.lastUsed)) : '<span class="muted">never</span>') + "</td>" +
    '<td style="text-align:right"><button class="danger small" data-key-drop="' + esc(k.id) +
      '" data-key-name="' + esc(k.name) + '">Take back</button></td></tr>');

  box.innerHTML =
    "<h3>Keys for other programs</h3>" +
    '<p class="muted">Give a program a key of its own instead of the token: it can do only as much as ' +
    "its level, and it can be taken back without changing anything for anyone else. " +
    "<b>read</b> looks · <b>control</b> and runs, queues, stops · <b>write</b> and changes tasks, " +
    "schedules and files · <b>admin</b> everything.</p>" +
    (made
      ? '<div class="key-made"><p><b>' + esc(made.name) + "</b> — copy it now: it is not kept, and cannot be shown again.</p>" +
        '<p><input id="key-made" type="text" readonly value="' + esc(made.key) + '"> ' +
        '<button type="button" class="small" id="key-copy">Copy</button></p></div>'
      : "") +
    (rows.length
      ? "<table><thead><tr><th>Name</th><th>Level</th><th>Made</th><th>Last used</th><th></th></tr></thead><tbody>" +
        rows.join("") + "</tbody></table>"
      : '<p class="muted">No keys yet.</p>') +
    '<form id="key-form" class="key-form">' +
      '<input id="key-name" type="text" placeholder="what it is for: home assistant, sonarr…" maxlength="40">' +
      '<select id="key-scope"><option value="read">read</option><option value="control" selected>control</option>' +
        '<option value="write">write</option><option value="admin">admin</option></select>' +
      '<button type="submit" class="small">Make a key</button>' +
    "</form>" +
    '<p id="key-error" class="error"></p>';

  if (made) {
    $("key-made").addEventListener("focus", (e) => e.target.select());
    $("key-copy").addEventListener("click", async () => {
      try {
        await navigator.clipboard.writeText(made.key);
        toast("key copied");
      } catch (e) {
        $("key-made").focus();
        toast("select the key and copy it");
      }
    });
  }
  $("key-form").addEventListener("submit", async (event) => {
    event.preventDefault();
    const result = await api("POST", "/keys", { name: $("key-name").value, scope: $("key-scope").value });
    if (result.status !== 201) {
      $("key-error").textContent = reasonFrom(result);
      return;
    }
    drawKeys(result.data);
  });
}

// ---- the program's own settings ---------------------------------------------------

// What each of rclone's log levels puts in a transfer's log.
const logLevelWords = {
  ERROR: "ERROR — only what went wrong",
  NOTICE: "NOTICE — and rclone's notices",
  INFO: "INFO — and each file copied (the usual)",
  DEBUG: "DEBUG — everything rclone does; long",
};

// The groups of the window's Preferences the page shows, in its order.
const settingGroups = {
  rclone: ["rclone", ""],
  folders: ["Folders", "Where Browse starts in the transfer form."],
  log: ["The program's own log", ""],
  scripts: ["Scripts", "Commands run on the machine the program runs on, by whoever can change this page's settings."],
};

// One of the window's Preferences, as the kind of thing it is.
function settingInput(p) {
  const id = "pref-" + p.name;
  const off = p.fromEnvironment ? ' disabled title="' + esc(p.environment) + ' sets it: change it where the program is started"' : "";
  const help = p.help ? '<span class="help">' + esc(p.help) + "</span>" : "";
  if (p.kind === "bool") {
    return '<label class="check"><input type="checkbox" id="' + id + '" data-pref="' + esc(p.name) + '"' +
      (p.value ? " checked" : "") + off + "> " + esc(p.label) + "</label>" + help;
  }
  let input;
  if (p.kind === "choice") {
    input = '<select id="' + id + '" data-pref="' + esc(p.name) + '"' + off + ">" + (p.choices || []).map((c) =>
      '<option value="' + esc(c) + '"' + (c === p.value ? " selected" : "") + ">" + esc(c) + "</option>").join("") + "</select>";
  } else {
    input = '<input id="' + id + '" data-pref="' + esc(p.name) + '" spellcheck="false" type="' +
      (p.kind === "number" ? 'number" min="' + p.min + '" max="' + p.max : "text") + '" value="' + esc(p.value) + '"' + off + ">";
  }
  return "<label>" + esc(p.label) + input + help + "</label>";
}

// What was changed on the tab, as PUT /settings takes it. Only what changed:
// a value that was never touched is not held to the rules again.
function changedPreferences(preferences) {
  const changed = {};
  for (const p of preferences) {
    const el = $("pref-" + p.name);
    if (!el || el.disabled) continue;
    const now = p.kind === "bool" ? el.checked : p.kind === "number" ? Number(el.value) : el.value.trim();
    if (now !== p.value) changed[p.name] = now;
  }
  return changed;
}

async function drawSettings() {
  const box = $("tab-settings");
  if (!box) return;
  const answer = await api("GET", "/settings").catch(() => null);
  if (!answer) return;
  if (answer.status === 403) {
    box.innerHTML = '<p class="muted">The settings of the program are changed by an administrator.</p>';
    return;
  }
  if (answer.status !== 200) return;
  const s = answer.data;
  const fixed = (yes, name) => yes ? ' disabled title="' + name + ' sets it: change it where the program is started"' : "";
  const preferences = s.preferences || [];
  const groups = Object.keys(settingGroups).map((group) => {
    const mine = preferences.filter((p) => p.group === group);
    if (!mine.length) return "";
    return '<fieldset data-group="' + group + '"><legend>' + esc(settingGroups[group][0]) + "</legend>" +
      (settingGroups[group][1] ? '<p class="muted">' + esc(settingGroups[group][1]) + "</p>" : "") +
      mine.map(settingInput).join("") + "</fieldset>";
  }).join("");
  box.innerHTML =
    '<form id="settings-form" class="settings-form">' +
      '<p class="muted">The program\'s own settings, the same as the window\'s Preferences. How the window looks is set in the window.</p>' +
      '<fieldset data-group="program"><legend>Program</legend>' +
      '<p><label>A stream stops itself after it has not been played for (minutes, 0 for never)' +
        '<input id="set-idle" type="number" min="0" max="10080" value="' + esc(s.streamIdleMinutes) + '"' +
        fixed(s.streamIdleFromEnvironment, "RB_STREAM_IDLE_MINUTES") + "></label></p>" +
      '<p><label>The folders of the machine the program runs on that the API may use — one a line; empty: every folder' +
        '<textarea id="set-roots" rows="4"' + fixed(s.localRootsFromEnvironment, "RB_LOCAL_ROOTS") + ">" +
        esc((s.localRoots || []).join("\n")) + "</textarea></label></p>" +
      '<p><label>How much rclone writes into a transfer\'s log — from the next transfer on' +
        '<select id="set-log-level"' + fixed(s.rcloneLogLevelFromEnvironment, "RB_RCLONE_LOG_LEVEL") + ">" +
        (s.rcloneLogLevels || ["ERROR", "NOTICE", "INFO", "DEBUG"]).map((level) =>
          '<option value="' + level + '"' + (level === s.rcloneLogLevel ? " selected" : "") + ">" +
          esc(logLevelWords[level] || level) + "</option>").join("") +
        "</select></label></p>" +
      "</fieldset>" +
      groups +
      ((s.streamIdleFromEnvironment || s.localRootsFromEnvironment || s.rcloneLogLevelFromEnvironment ||
        preferences.some((p) => p.fromEnvironment))
        ? '<p class="muted">What the environment sets is shown, and is changed where the program is started.</p>' : "") +
      '<p><button type="submit">Save</button> <span id="settings-state" class="error"></span></p>' +
    "</form>";
  $("settings-form").addEventListener("submit", async (event) => {
    event.preventDefault();
    const body = {};
    if (!s.streamIdleFromEnvironment) body.streamIdleMinutes = Number($("set-idle").value);
    if (!s.rcloneLogLevelFromEnvironment) body.rcloneLogLevel = $("set-log-level").value;
    if (!s.localRootsFromEnvironment) {
      body.localRoots = $("set-roots").value.split("\n").map((l) => l.trim()).filter(Boolean);
      if (!body.localRoots.length && (s.localRoots || []).length &&
          !await askYes("Let the API use every folder of the machine?\n\n" +
                        "Keys and the page will be able to read and write anywhere the program can.")) return;
    }
    const changed = changedPreferences(preferences);
    if (Object.keys(changed).length) body.preferences = changed;
    const result = await api("PUT", "/settings", body).catch(() => null);
    if (!result || result.status !== 200) {
      $("settings-state").textContent = result ? reasonFrom(result) : "could not reach the daemon";
      return;
    }
    toast("saved");
    drawSettings();
  });
}

// ---- webhooks: addresses told when a job ends ---------------------------------

const hookFormats = {
  json: "JSON — the whole event",
  text: "Text — one line (ntfy, Gotify)",
  slack: "Slack",
  discord: "Discord",
};

async function drawHooks(editing) {
  const box = $("api-hooks");
  if (!box) return;
  let answer;
  try {
    answer = await api("GET", "/webhooks");
  } catch (e) {
    return;
  }
  if (answer.status === 403) {
    box.innerHTML = '<p class="muted">Webhooks are managed by an administrator.</p>';
    return;
  }
  if (answer.status !== 200) return;
  const hooks = answer.data || [];
  const shown = hooks.find((h) => h.id === editing) || null;

  const rows = hooks.map((h) =>
    "<tr><td>" + esc(h.name) + '<div class="muted small">' + esc(h.url) + "</div></td>" +
    "<td>" + esc(h.format) + "</td>" +
    "<td>" + (h.failuresOnly ? "when one fails" : "when one ends") +
      (h.everyJob ? " · every job" : " · transfers") + (h.hasSecret ? " · signed" : "") + "</td>" +
    "<td>" + (h.lastResult ? esc(h.lastResult) + '<div class="muted small">' + esc(when(h.lastAt)) + "</div>"
                           : '<span class="muted">not yet</span>') + "</td>" +
    '<td style="text-align:right">' +
      '<button class="ghost small" data-hook-test="' + esc(h.id) + '">Test</button> ' +
      '<button class="ghost small" data-hook-edit="' + esc(h.id) + '">Change</button> ' +
      '<button class="danger small" data-hook-drop="' + esc(h.id) + '" data-hook-name="' + esc(h.name) + '">Remove</button>' +
    "</td></tr>");

  const v = (field, otherwise) => (shown ? shown[field] : otherwise);
  box.innerHTML =
    "<h3>Webhooks</h3>" +
    '<p class="muted">Addresses told when a job ends — a phone through ntfy, a chat channel, Sonarr, a script. ' +
    "They are sent the job as <code>/jobs</code> says it; with a secret, each is signed " +
    "(<code>X-Rb-Signature: sha256=…</code>).</p>" +
    (rows.length
      ? "<table><thead><tr><th>Where</th><th>As</th><th>When</th><th>Last</th><th></th></tr></thead><tbody>" +
        rows.join("") + "</tbody></table>"
      : '<p class="muted">No webhooks yet.</p>') +
    '<form id="hook-form" class="key-form">' +
      '<input id="hook-url" type="url" placeholder="https://ntfy.sh/my-topic" value="' + esc(v("url", "")) + '">' +
      '<input id="hook-name" type="text" placeholder="name (optional)" maxlength="40" value="' + esc(v("name", "")) + '">' +
      '<select id="hook-format">' + Object.keys(hookFormats).map((f) =>
        '<option value="' + f + '"' + (v("format", "json") === f ? " selected" : "") + ">" + esc(hookFormats[f]) + "</option>").join("") +
      "</select>" +
      '<label class="check"><input type="checkbox" id="hook-failures"' + (v("failuresOnly", false) ? " checked" : "") + "> only failures</label>" +
      '<label class="check"><input type="checkbox" id="hook-every"' + (v("everyJob", false) ? " checked" : "") + "> every job, not only transfers</label>" +
      '<input id="hook-secret" type="password" autocomplete="new-password" placeholder="' +
        (shown && shown.hasSecret ? "secret: kept unless changed" : "secret (optional)") + '">' +
      '<button type="submit" class="small">' + (shown ? "Save" : "Add") + "</button>" +
      (shown ? ' <button type="button" class="ghost small" id="hook-cancel">Cancel</button>' : "") +
    "</form>" +
    '<p id="hook-error" class="error"></p>';

  $("hook-form").addEventListener("submit", async (event) => {
    event.preventDefault();
    const body = {
      url: $("hook-url").value,
      name: $("hook-name").value,
      format: $("hook-format").value,
      failuresOnly: $("hook-failures").checked,
      everyJob: $("hook-every").checked,
      secret: $("hook-secret").value,
    };
    const result = shown
      ? await api("PUT", "/webhooks/" + encodeURIComponent(shown.id), body)
      : await api("POST", "/webhooks", body);
    if (result.status !== 200 && result.status !== 201) {
      $("hook-error").textContent = reasonFrom(result);
      return;
    }
    toast(shown ? "webhook changed" : "webhook added — Test sends it a made-up event");
    drawHooks();
  });
  if (shown) $("hook-cancel").addEventListener("click", () => drawHooks());
}

$("tab-api").addEventListener("click", async (event) => {
  const hookButton = event.target.closest("button[data-hook-test],button[data-hook-edit],button[data-hook-drop]");
  if (hookButton) {
    const d = hookButton.dataset;
    if (d.hookEdit) return drawHooks(d.hookEdit);
    if (d.hookDrop) {
      if (!await askYes("Stop telling \"" + d.hookName + "\" when jobs end?")) return;
      if (await command("DELETE", "/webhooks/" + encodeURIComponent(d.hookDrop))) drawHooks();
      return;
    }
    hookButton.disabled = true;
    const answer = await api("POST", "/webhooks/" + encodeURIComponent(d.hookTest) + "/test", {});
    hookButton.disabled = false;
    toast(answer.status === 200 ? "it answered " + answer.data.status : reasonFrom(answer));
    drawHooks();
    return;
  }
  const drop = event.target.closest("button[data-key-drop]");
  if (drop) {
    if (!await askYes("Take back the key \"" + drop.dataset.keyName + "\"?\n\n" +
                 "Whatever uses it is refused from its next request.")) return;
    if (await command("DELETE", "/keys/" + encodeURIComponent(drop.dataset.keyDrop))) drawKeys();
    return;
  }
  const button = event.target.closest("button[data-api-try]");
  if (!button) return;
  const path = button.dataset.apiTry;
  const out = $("tab-api").querySelector('[data-api-out="' + CSS.escape(path) + '"]');
  out.classList.remove("hidden");
  out.textContent = "…";
  try {
    const answer = await api("GET", path);
    const text = typeof answer.data === "string" ? answer.data : JSON.stringify(answer.data, null, 2);
    out.textContent = answer.status + "\n" + (text.length > 20000 ? text.slice(0, 20000) + "\n…" : text);
  } catch (e) {
    out.textContent = "could not reach the daemon";
  }
});

// ---- machines: this one as a hub (H3) --------------------------------------
//
// A hub hands other machines' pages on under /n/<id>/ (ApiServer::relayToNode).
// Whichever machine this page came from, the hub is the one at the root of
// this address, and the list of machines is its: asked there, with the same
// secret, which is the hub's. A page under some other prefix -- a proxy of
// somebody's own -- has no hub, and no Machines tab.

const UNDER_HUB = BASE === "/" || BASE.startsWith("/n/");
// The machine this page is: "" for the hub itself (also /n/local/).
const HERE = BASE.startsWith("/n/") && BASE !== "/n/local/" ? BASE.split("/")[2] : "";
let machines = null; // the hub's list, once it has said; null: not an administrator, or no hub

async function hubApi(method, path, body, signal) {
  return apiTo("/api/v1" + path, method, body, signal);
}

// Where a machine's page and API are, from the root of this address.
const machineBase = (id) => (id ? "/n/" + encodeURIComponent(id) + "/" : "/");

async function loadMachines() {
  if (!UNDER_HUB) return;
  const answer = await hubApi("GET", "/nodes").catch(() => null);
  machines = answer && answer.status === 200 ? answer.data || [] : null;
  // The tab for an administrator of the hub: one with nothing added yet is
  // where the first one is added.
  document.querySelector('#tabs button[data-tab="machines"]').classList.toggle("hidden", machines === null);
  const pick = $("machine");
  if (!machines || !machines.length) {
    pick.classList.add("hidden");
    return;
  }
  pick.innerHTML = '<option value="">This machine (hub)</option>' + machines.map((m) =>
    '<option value="' + esc(m.id) + '">' + esc(m.name || m.id) + "</option>").join("");
  pick.value = HERE;
  pick.classList.remove("hidden");
}

$("machine").addEventListener("change", (event) => {
  // The same tab on the other machine; a folder of this one means nothing there.
  location.href = machineBase(event.target.value) + "#/" + tab;
});

// One machine's state, from its own /system, through the hub. Three seconds:
// one that is off says nothing, and the others are not kept waiting for it.
async function machineState(id) {
  const stop = new AbortController();
  const timer = setTimeout(() => stop.abort(), 3000);
  try {
    const answer = await apiTo(machineBase(id) + "api/v1/system", "GET", undefined, stop.signal);
    if (answer.status !== 200) return { off: reasonFrom(answer) };
    return { system: answer.data };
  } catch (e) {
    return { off: stop.signal.aborted ? "no answer in 3 seconds" : "could not reach it" };
  } finally {
    clearTimeout(timer);
  }
}

function machineStateText(state, id) {
  if (state.off) return '<span class="tag error">offline</span> <span class="muted">' + esc(state.off) + "</span>";
  const s = state.system;
  const parts = [s.transferring ? s.transferring + " moving · " + bytes(s.speed || 0) + "/s"
                                : (s.runningJobs ? s.runningJobs + " running" : "idle")];
  if (s.queued) parts.push(s.queued + " queued" + (s.queueRunning ? "" : " (paused)"));
  if (!s.schedulerRunning) parts.push("scheduler paused");
  // H7: what needs looking at, and what comes next, without opening it. A
  // machine too old to say either has neither key, and gets neither line.
  let more = "";
  const f = s.lastFailed;
  if (f) {
    more += '<div class="small" data-machine-failed="' + esc(id) + '">' +
      '<a class="error" href="' + esc(machineBase(id) + "#/history/" + encodeURIComponent(f.requestId)) + '">failed: ' +
      esc(f.taskName || f.info || "a run") + "</a> " +
      '<span class="muted">' + esc(when(f.finishedAt)) + "</span></div>";
  }
  const n = s.nextRun;
  if (n) {
    more += '<div class="small muted" data-machine-next="' + esc(id) + '">next: ' +
      esc(n.name || n.taskName || "a schedule") + " · " + esc(when(n.at)) +
      (s.schedulerRunning ? "" : " (scheduler paused)") + "</div>";
  }
  return '<span class="tag finished">online</span> ' + esc(parts.join(" · ")) + more +
    '<div class="muted small">rclone ' + esc(s.rcloneVersion || "?") + "</div>";
}

// H7: every machine that answered, added up, above the cards.
function machineTotalsText(states) {
  const on = states.filter((x) => !x.off && x.system);
  const off = states.length - on.length;
  const moving = on.reduce((n, x) => n + (x.system.transferring || 0), 0);
  const speed = on.reduce((n, x) => n + (x.system.speed || 0), 0);
  const failed = on.filter((x) => x.system.lastFailed).length;
  const parts = [on.length + " of " + states.length + " online"];
  parts.push(moving ? moving + " moving · " + bytes(speed) + "/s all together" : "nothing moving");
  if (off) parts.push(off + " offline");
  if (failed) parts.push(failed + " with a failed run");
  return parts.join(" · ");
}

async function drawMachines(editing) {
  const box = $("tab-machines");
  if (!box) return;
  await loadMachines();
  if (machines === null) {
    box.innerHTML = '<p class="muted">Machines are managed by an administrator of the hub.</p>';
    return;
  }
  const shown = machines.find((m) => m.id === editing) || null;
  const all = [{ id: "", name: "This machine (hub)", url: location.origin }].concat(machines);
  // A card for each, with a picture of its window where it has one: what a
  // remote-desktop program's front page looks like. The picture opens its
  // desktop where there is one, its web page otherwise.
  const cards = all.map((m) =>
    '<div class="machine-card' + (m.id === HERE ? " here" : "") + '" data-machine-row="' + esc(m.id) + '">' +
      '<button type="button" class="machine-shot" data-machine-go="' + esc(m.id) + '" title="' +
        (m.desktopPath ? "open its desktop" : "open its web page") + '">' +
        '<img alt="" class="hidden" data-machine-shot="' + esc(m.id) + '">' +
        '<span class="machine-noshot muted" data-machine-noshot="' + esc(m.id) + '">' +
          (m.desktopPath ? "desktop" : "web page") + "</span>" +
      "</button>" +
      '<div class="machine-info">' +
        "<b>" + esc(m.name || m.id) + "</b>" + (m.id === HERE ? ' <span class="tag scope">this page</span>' : "") +
        '<div class="muted small">' + esc(m.url) + "</div>" +
        '<div data-machine-state="' + esc(m.id) + '"><span class="muted">asking…</span></div>' +
      "</div>" +
      '<div class="machine-actions">' +
        (m.desktopPath
          ? '<button class="small" data-machine-desktop="' + esc(m.id) + '" title="its window, as its selkies streams it">Desktop</button> '
          : "") +
        '<button class="' + (m.desktopPath ? "ghost " : "") + 'small" data-machine-open="' + esc(m.id) + '">Web page</button> ' +
        (m.id
          ? '<button class="ghost small" data-machine-test="' + esc(m.id) + '">Test</button> ' +
            '<button class="ghost small" data-machine-edit="' + esc(m.id) + '">Change</button> ' +
            '<button class="danger small" data-machine-drop="' + esc(m.id) + '" data-machine-name="' +
              esc(m.name || m.id) + '">Remove</button>'
          : "") +
      "</div>" +
    "</div>");

  box.innerHTML =
    '<div class="api-keys">' +
    "<h3>Machines</h3>" +
    '<p class="muted">Other machines running Rclone Browser, opened from here with this page\'s sign-in: ' +
    "each keeps its own transfers, files and history, and this one only hands its page on " +
    "(<code>/n/&lt;id&gt;/</code>). Only an administrator of this machine gets through.</p>" +
    '<p id="machines-total"><span class="muted">asking every machine…</span></p>' +
    '<div class="machine-grid">' + cards.join("") + "</div>" +
    '<p><button type="button" class="ghost small" id="machines-refresh">Ask again</button></p>' +
    "</div>" +
    '<div class="api-keys">' +
    "<h3>" + (shown ? "Change " + esc(shown.name || shown.id) : "Add a machine") + "</h3>" +
    '<p class="muted">The key: on that machine, the <b>API</b> tab, Keys for other programs, ' +
    "one with the level <b>admin</b>. The address: where its page opens, " +
    "e.g. <code>http://saltbox.tailnet.ts.net:19999</code>, nothing after. " +
    "The desktop address (optional): where its window is streamed (selkies), " +
    "e.g. <code>http://saltbox.tailnet.ts.net:3000</code>; empty for one without a window.</p>" +
    '<form id="machine-form" class="key-form">' +
      (shown ? "" : '<input id="machine-id" type="text" placeholder="id in the address: saltbox" maxlength="32" ' +
        'pattern="[a-z0-9][a-z0-9\\-]*" spellcheck="false">') +
      '<input id="machine-name" type="text" placeholder="name shown (optional)" maxlength="40" value="' +
        esc(shown ? shown.name : "") + '">' +
      '<input id="machine-url" type="url" placeholder="http://host:19999" spellcheck="false" value="' +
        esc(shown ? shown.url : "") + '">' +
      '<input id="machine-desktop" type="url" placeholder="desktop: http://host:3000 (optional)" spellcheck="false" value="' +
        esc(shown ? shown.desktop || "" : "") + '">' +
      '<input id="machine-key" type="password" autocomplete="new-password" placeholder="' +
        (shown ? "key: kept unless changed" : "its admin key") + '">' +
      '<button type="submit" class="small">' + (shown ? "Save" : "Add") + "</button>" +
      (shown ? ' <button type="button" class="ghost small" id="machine-cancel">Cancel</button>' : "") +
    "</form>" +
    '<p id="machine-error" class="error"></p>' +
    "</div>";

  $("machine-form").addEventListener("submit", async (event) => {
    event.preventDefault();
    const body = { name: $("machine-name").value, url: $("machine-url").value, key: $("machine-key").value,
                   desktop: $("machine-desktop").value.trim() };
    if (!shown) body.id = $("machine-id").value.trim();
    const result = shown
      ? await hubApi("PUT", "/nodes/" + encodeURIComponent(shown.id), body)
      : await hubApi("POST", "/nodes", body);
    if (result.status !== 200 && result.status !== 201) {
      $("machine-error").textContent = reasonFrom(result);
      return;
    }
    toast(shown ? "machine changed" : "machine added");
    drawMachines();
  });
  if (shown) $("machine-cancel").addEventListener("click", () => drawMachines());
  fillMachineStates(all);
  fillMachineShots(all);
}

// Each machine's window as it is now, through the hub, every ten seconds
// while the page is shown. A picture, not a stream: a few kilobytes now and
// then rather than every machine streaming at once.
let shotTimer = null;
const shotUrls = {};
async function machineShot(id) {
  const stop = new AbortController();
  const timer = setTimeout(() => stop.abort(), 5000);
  try {
    const response = await fetch(machineBase(id) + "api/v1/screen",
      { headers: secret ? { Authorization: "Bearer " + secret } : {}, signal: stop.signal });
    if (!response.ok) return null;
    return URL.createObjectURL(await response.blob());
  } catch (e) {
    return null;
  } finally {
    clearTimeout(timer);
  }
}
function fillMachineShots(all) {
  clearTimeout(shotTimer);
  const box = $("tab-machines");
  for (const m of all) {
    machineShot(m.id).then((url) => {
      const img = box.querySelector('[data-machine-shot="' + CSS.escape(m.id) + '"]');
      const none = box.querySelector('[data-machine-noshot="' + CSS.escape(m.id) + '"]');
      if (!img) { if (url) URL.revokeObjectURL(url); return; }
      if (url) {
        if (shotUrls[m.id]) URL.revokeObjectURL(shotUrls[m.id]);
        shotUrls[m.id] = url;
        img.src = url;
      }
      img.classList.toggle("hidden", !url);
      if (none) none.classList.toggle("hidden", !!url);
      img.dataset.asked = url ? "picture" : "none"; // asked, and what came back
    });
  }
  shotTimer = setTimeout(() => {
    if (tab === "machines" && !document.hidden && machines) fillMachineShots(all);
  }, 10000);
}

// Every machine asked at once; each row filled as its answer comes.
function fillMachineStates(all) {
  const asked = all.map((m) =>
    machineState(m.id).then((state) => {
      const cell = $("tab-machines").querySelector('[data-machine-state="' + CSS.escape(m.id) + '"]');
      if (cell) cell.innerHTML = machineStateText(state, m.id);
      return state;
    }));
  // Each machine is asked for at most three seconds, so this comes at most
  // three seconds after the last card filled in.
  Promise.all(asked).then((states) => {
    const line = $("machines-total");
    if (line) line.textContent = machineTotalsText(states);
  });
}

$("tab-machines").addEventListener("click", async (event) => {
  if (event.target.id === "machines-refresh") return drawMachines();
  const button = event.target.closest(
    "button[data-machine-go],button[data-machine-open],button[data-machine-desktop],button[data-machine-test],button[data-machine-edit],button[data-machine-drop]");
  if (!button) return;
  const d = button.dataset;
  if (d.machineGo !== undefined) {
    const m = (machines || []).find((x) => x.id === d.machineGo);
    if (m && m.desktopPath) {
      const other = $("tab-machines").querySelector('button[data-machine-desktop="' + CSS.escape(m.id) + '"]');
      if (other) other.click();
      return;
    }
    location.href = machineBase(d.machineGo) + "#/jobs";
    return;
  }
  if (d.machineDesktop) {
    // A pass first (an HttpOnly cookie this page cannot read), then the
    // window in a tab of its own. The tab is opened now, while the click
    // still counts as one, and sent on once the pass is there.
    const opened = window.open("about:blank", "_blank");
    const answer = await hubApi("POST", "/nodes/" + encodeURIComponent(d.machineDesktop) + "/desktop", {}).catch(() => null);
    if (!answer || answer.status !== 200) {
      if (opened) opened.close();
      toast(answer ? reasonFrom(answer) : "could not reach the hub");
      return;
    }
    const path = answer.data.path || machineBase(d.machineDesktop) + "desktop/";
    if (opened) {
      opened.opener = null;
      opened.location.href = path;
    } else {
      location.href = path;
    }
    return;
  }
  if (d.machineOpen !== undefined) {
    location.href = machineBase(d.machineOpen) + "#/jobs";
    return;
  }
  if (d.machineEdit) return drawMachines(d.machineEdit);
  if (d.machineDrop) {
    if (!await askYes("Stop reaching \"" + d.machineName + "\" from here?\n\n" +
                      "Its address and key are forgotten here. Nothing on that machine changes.")) return;
    const answer = await hubApi("DELETE", "/nodes/" + encodeURIComponent(d.machineDrop)).catch(() => null);
    if (!answer || answer.status !== 200) toast(answer ? reasonFrom(answer) : "could not reach the hub");
    drawMachines();
    return;
  }
  button.disabled = true;
  const answer = await hubApi("POST", "/nodes/" + encodeURIComponent(d.machineTest) + "/test", {}).catch(() => null);
  button.disabled = false;
  toast(!answer ? "could not reach the hub"
    : answer.status === 200 ? "it answered: rclone " + ((answer.data.system || {}).rcloneVersion || "?")
    : reasonFrom(answer));
});

// ---- the transfer form ------------------------------------------------------
//
// One form for a transfer started now and for a saved task, because they are
// the same thing: the window's dialog is both, and so is this. Every control
// that stands for a field of a task carries the field's name, so reading the
// form and filling it are each one loop rather than forty lines.

const form = { type: "upload", id: "", isFolder: null, base: "", leaf: "", watch: null };

const formFields = () => Array.from($("taskbox").querySelectorAll("[data-field]"));

// Which end is on a remote: what a download comes from, where an upload goes.
const remoteEnd = () => (form.type === "download" ? "source" : "dest");
const localEnd = () => (form.type === "download" ? "dest" : "source");

// An end, put into its controls. The one on a remote is a remote chosen from
// the ones there are and a path inside it; the other is a path.
function setEnd(which, value) {
  value = value || "";
  const input = $("task-" + which);
  if (which !== remoteEnd()) {
    input.value = value;
    return;
  }

  const at = value.indexOf(":");
  const name = at > 0 ? value.slice(0, at) : "";
  const names = state.remotes.map((r) => r.name);
  const options = names.map((n) =>
    '<option value="' + esc(n) + '">' + esc(n) + ":</option>");
  // A task can outlive its remote. It is shown as it is, and said to be so.
  if (name && !names.includes(name)) {
    options.unshift('<option value="' + esc(name) + '">' + esc(name) + ": — not a remote here</option>");
  }
  if (!name) options.unshift('<option value="">choose a remote…</option>');

  const select = $("task-" + which + "-remote");
  select.innerHTML = options.join("");
  select.value = name;
  input.value = at > 0 ? value.slice(at + 1) : value;
}

function getEnd(which) {
  const typed = $("task-" + which).value.trim();
  if (which !== remoteEnd()) return typed;
  const name = $("task-" + which + "-remote").value;
  return name ? name + ":" + typed.replace(/^\/+/, "") : "";
}

function endNote(which, text, bad) {
  const note = $("task-" + which + "-note");
  note.textContent = text;
  note.classList.toggle("bad", !!bad);
  $("task-" + which).classList.toggle("bad", !!bad && which === localEnd());
  $("task-" + which + "-remote").classList.toggle("bad", !!bad && which === remoteEnd());
}

// Says what the two ends are while they are being typed, rather than after
// the task has been saved with something that is not there in it. The
// daemon checks again when it saves; this is so nobody has to find out then.
async function checkEnds() {
  const far = remoteEnd();
  const near = localEnd();

  const name = $("task-" + far + "-remote").value;
  const known = state.remotes.some((r) => r.name === name);
  endNote(far, !name ? "choose a remote" : known ? "" : name + ": is not a remote here", !known);

  const path = getEnd(near);
  if (!path) {
    endNote(near, "", false);
    return;
  }
  let answer;
  try {
    answer = await api("GET", "/local/stat?path=" + encodeURIComponent(path));
  } catch (e) {
    return;
  }
  if (getEnd(near) !== path) return; // typed on since

  if (answer.status !== 200) {
    endNote(near, reasonFrom(answer), true);
  } else if (form.type === "upload") {
    if (!answer.data.exists) {
      endNote(near, "there is no such file or folder on the machine the program runs on", true);
    } else {
      form.isFolder = answer.data.isDir;
      endNote(near, answer.data.isDir ? "a folder" : "a file", false);
    }
  } else if (answer.data.exists && !answer.data.isDir) {
    endNote(near, "that is a file; a download needs a folder to go into", true);
  } else {
    endNote(near, answer.data.exists ? "a folder" : "not there yet — it will be made", false);
  }
}

let endsTimer = 0;
function endsChanged() {
  clearTimeout(endsTimer);
  endsTimer = setTimeout(checkEnds, 350);
}

function formFill(task) {
  for (const el of formFields()) {
    const value = task[el.dataset.field];
    if (el.type === "checkbox") el.checked = !!value;
    else el.value = value === undefined || value === null ? "" : value;
  }
  for (const radio of document.getElementsByName("task-operation")) {
    radio.checked = radio.value === (task.operation || "copy");
  }
  for (const which of ["source", "dest"]) {
    $("task-" + which + "-remote").classList.toggle("hidden", which !== remoteEnd());
    $("task-" + which).placeholder = which === remoteEnd()
      ? "folder/inside/the/remote — empty is its top"
      : "a path on the machine the program runs on";
    endNote(which, "", false);
    setEnd(which, task[which]);
  }
  formRules();
  drawExtra();
  for (const key of PATTERN_KEYS) drawPatterns(key);
  unitsFill();
  checkEnds();
}

function formRead() {
  const task = { type: form.type };
  for (const el of formFields()) {
    const key = el.dataset.field;
    if (el.type === "checkbox") task[key] = el.checked;
    else if (key === "maxDepth") task[key] = Math.max(0, parseInt(el.value, 10) || 0);
    else task[key] = el.value;
  }
  for (const radio of document.getElementsByName("task-operation")) {
    if (radio.checked) task.operation = radio.value;
  }
  task.source = getEnd("source");
  task.dest = getEnd("dest");
  if (form.isFolder !== null) task.isFolder = form.isFolder;
  return task;
}

// ---- a number and its unit --------------------------------------------------
//
// rclone takes "10M" and "3d" as text, and the window has a box to type them
// into. Here the number is typed and the unit chosen, so "10 MB", "3 days"
// and every other near miss cannot be written. What is saved is the same
// text either way.

const UNIT_KEYS = ["bandwidth", "minSize", "minAge", "maxAge"];
// What a bare number means to rclone, which is what to show for one.
const UNIT_DEFAULT = { bandwidth: "K", minSize: "K", minAge: "s", maxAge: "s" };

const unitPart = (kind, key) =>
  $("taskbox").querySelector("[data-unit-" + kind + '="' + key + '"]');
const unitSaved = (key) =>
  $("taskbox").querySelector('input[type="hidden"][data-field="' + key + '"]');

function unitsFill() {
  for (const key of UNIT_KEYS) {
    const saved = unitSaved(key).value.trim();
    const number = unitPart("number", key);
    const choice = unitPart("choice", key);
    const note = unitPart("note", key);
    number.value = "";
    choice.value = UNIT_DEFAULT[key];
    note.textContent = "";
    note.classList.remove("bad");
    if (!saved) continue;

    // Sizes are the same in either case and with or without "i" and "B"
    // ("1.5Gi", "2mb"); ages are not ("m" is minutes, "M" months).
    const found = /^([0-9]+(?:\.[0-9]+)?)([a-zA-Z]*)$/.exec(saved);
    let unit = found ? found[2] : null;
    if (unit !== null && !key.endsWith("Age")) {
      unit = unit ? unit[0].toUpperCase() : UNIT_DEFAULT[key];
    } else if (unit === "") {
      unit = UNIT_DEFAULT[key];
    }
    const known = unit !== null &&
      Array.from(choice.options).some((o) => o.value === unit);
    if (known) {
      number.value = found[1];
      choice.value = unit;
    } else {
      // Something the window let through that is not one number and a unit:
      // a timetable of rates, "1h30m", a date. Kept as it is until a number
      // is typed over it, and said to be there.
      note.textContent = "set to " + saved + " — kept as it is unless a number is typed here";
    }
  }
}

function unitChanged(key) {
  const number = unitPart("number", key).value.trim();
  const note = unitPart("note", key);
  // Emptying the number un-sets it, unless what is there was never a number
  // in the first place and has not been typed over.
  if (!number && note.textContent) return;
  note.textContent = "";
  unitSaved(key).value = number ? number + unitPart("choice", key).value : "";
}

// ---- patterns: one at a time ------------------------------------------------
//
// Include, exclude and filter are lists, and a list typed into a box one to
// a line is a list with no way to see where one ends -- a trailing space, a
// blank line, two patterns on one line. So each is added on its own and
// shown as a row. What is saved is still one to a line.

const PATTERN_KEYS = ["included", "excluded", "filtered"];

const patternPart = (kind, key) =>
  $("taskbox").querySelector("[data-pattern-" + kind + '="' + key + '"]');
const patternSaved = (key) =>
  $("taskbox").querySelector('textarea[data-field="' + key + '"]');
const patternLines = (key) =>
  patternSaved(key).value.split("\n").map((line) => line.trim()).filter(Boolean);

function drawPatterns(key) {
  const lines = patternLines(key);
  // The order of filter rules is what they mean, so it is shown and can be
  // changed; for the other two it makes no difference.
  const ordered = key === "filtered";
  patternPart("list", key).innerHTML = lines.length
    ? lines.map((line, i) =>
        '<div class="flag-row">' +
          (ordered ? '<span class="order">' + (i + 1) + "</span>" : "") +
          "<code>" + esc(line) + "</code>" +
          '<span class="grow"></span>' +
          (ordered && i > 0
            ? '<button type="button" class="ghost small" data-pattern-up="' + key + ":" + i + '">↑</button>'
            : "") +
          '<button type="button" class="ghost small" data-pattern-drop="' + key + ":" + i + '">Remove</button>' +
        "</div>").join("")
    : '<p class="muted">' + (ordered ? "No rules." : "No patterns.") + "</p>";
}

function patternWrite(key, lines) {
  patternSaved(key).value = lines.join("\n");
  drawPatterns(key);
}

function patternAdd(key) {
  const input = patternPart("new", key);
  const note = patternPart("note", key);
  const sign = patternPart("sign", key);
  let typed = input.value.trim();
  note.textContent = "";
  note.classList.remove("bad");
  if (!typed) return;

  if (sign) {
    // The + or - is the chooser's to say; one typed as well is dropped
    // rather than doubled.
    typed = sign.value + " " + typed.replace(/^[+-]\s+/, "");
  }
  const lines = patternLines(key);
  if (lines.includes(typed)) {
    note.textContent = typed + " is already in the list";
    note.classList.add("bad");
    return;
  }
  lines.push(typed);
  input.value = "";
  patternWrite(key, lines);
  input.focus();
}

$("taskbox").addEventListener("keydown", (event) => {
  const key = event.target.dataset && event.target.dataset.patternNew;
  if (!key || event.key !== "Enter") return;
  event.preventDefault();
  patternAdd(key);
});
$("taskbox").addEventListener("input", (event) => {
  const key = event.target.dataset && event.target.dataset.unitNumber;
  if (key) unitChanged(key);
});
$("taskbox").addEventListener("change", (event) => {
  const key = event.target.dataset && event.target.dataset.unitChoice;
  if (key) unitChanged(key);
});

// ---- extra flags: chosen, not typed ----------------------------------------
//
// The window's box is free text with completion. Here a flag is picked from
// what the rclone on this machine says it has, so one that is misspelt, or
// belongs to another build, cannot get into a task. What is saved is still
// the same text the window keeps, one flag to a line, so a task made in
// either place reads the same in the other.

const flags = { loaded: false, list: [] };

async function loadFlags() {
  if (flags.loaded) return;
  try {
    const answer = await api("GET", "/rclone/flags");
    if (answer.status === 200) {
      flags.list = answer.data.flags || [];
      flags.loaded = !!answer.data.loaded;
    }
  } catch (e) { /* said below, in the pane */ }
  drawExtra();
}

const flagNamed = (name) =>
  flags.list.find((f) => f.name === name || (f.short && f.short === name));

// The remote this transfer is to or from, as the list of remotes has it.
const formRemote = () => {
  const name = $("task-" + remoteEnd() + "-remote").value;
  return state.remotes.find((r) => r.name === name) || null;
};

// Whether a flag means anything to this transfer. Most do to any; a
// backend's own ("--drive-chunk-size") only where that backend is one of
// the two ends -- and one end is always the local disk.
//
// When the remote is a layer over another (crypt, union, alias) what is
// underneath cannot be told from here, so nothing is ruled out.
function flagApplies(flag) {
  if (!flag.backend || flag.backend === "local") return true;
  const remote = formRemote();
  if (!remote || remote.wraps) return true;
  return flag.backend === remote.flagPrefix;
}

// One line into arguments, the way the program does it: split at spaces
// that are not inside quotes, and the quotes dropped.
function splitArgs(line) {
  const args = [];
  let now = "";
  let quoted = false;
  let any = false;
  for (const ch of line) {
    if (ch === '"') {
      quoted = !quoted;
      any = true;
    } else if (!quoted && /\s/.test(ch)) {
      if (now || any) args.push(now);
      now = "";
      any = false;
    } else {
      now += ch;
    }
  }
  if (now || any) args.push(now);
  return args;
}

// The saved text as rows: a flag, and its value if it has one.
function parseExtra(text) {
  const rows = [];
  for (const line of (text || "").split("\n")) {
    for (const arg of splitArgs(line)) {
      const last = rows[rows.length - 1];
      if (last && last.value === null) {
        const flag = flagNamed(last.name);
        const owed = flags.loaded ? !!(flag && flag.takesValue) : !arg.startsWith("-");
        if (owed) {
          last.value = arg;
          continue;
        }
      }
      const equals = arg.indexOf("=");
      if (arg.startsWith("-") && equals > 0) {
        rows.push({ name: arg.slice(0, equals), value: arg.slice(equals + 1) });
      } else {
        rows.push({ name: arg, value: null });
      }
    }
  }
  return rows;
}

function writeExtra(rows) {
  $("task-extra").value = rows.map((row) => {
    if (row.value === null || row.value === "") return row.name;
    return row.name + " " + (/\s/.test(row.value) ? '"' + row.value + '"' : row.value);
  }).join("\n");
  drawExtra();
}

function drawExtra() {
  const rows = parseExtra($("task-extra").value);
  $("flag-list").innerHTML = rows.length
    ? rows.map((row, i) => {
        const flag = flagNamed(row.name);
        const bad = flags.loaded && !flag;
        return '<div class="flag-row' + (bad ? " bad" : "") + '" title="' +
                 esc(flag ? flag.description : "") + '">' +
               "<code>" + esc(row.name) + "</code>" +
               (row.value !== null ? "<span>" + esc(row.value) + "</span>" : "") +
               (bad ? '<span class="error">not a flag this rclone has, or not one a task may be given here</span>' : "") +
               (flag && !flagApplies(flag)
                 ? '<span class="aside">for ' + esc(flag.backend) + " remotes — this one is " +
                   esc(formRemote().type) + ", so rclone will take no notice of it</span>"
                 : "") +
               '<span class="grow"></span>' +
               '<button type="button" class="ghost small" data-flag-drop="' + i + '">Remove</button>' +
               "</div>";
      }).join("")
    : '<p class="muted">No extra flags.</p>';

  const remote = formRemote();
  const fitting = flags.list.filter(flagApplies).length;
  $("flag-state").textContent = flags.loaded
    ? (fitting === flags.list.length || !remote
        ? flags.list.length + " flags to choose from, as this rclone lists them."
        : fitting + " of this rclone's " + flags.list.length + " flags apply to " +
          remote.name + ": (" + remote.type + ") — the general ones and its own.")
    : "The list of flags has not come back from rclone, so a flag can be typed in full; it is checked when the task is saved.";
}

// The list to choose from. Clicking the box opens all of it, to be scrolled
// through; typing narrows it. `open` is whether to show it if it is not
// showing already -- something else changing (the remote, say) redraws a
// list that is open and leaves a closed one closed.
function flagMenu(open) {
  const typed = $("flag-name").value.trim().replace(/^-+/, "").toLowerCase();
  const menu = $("flag-menu");
  if (!flags.loaded || (!open && menu.classList.contains("hidden"))) {
    if (!flags.loaded) menu.classList.add("hidden");
    return;
  }
  const every = $("flag-all").checked;
  const offered = flags.list.filter((flag) => every || flagApplies(flag));

  let found;
  if (!typed) {
    // Everything, with this remote's own first: they are the ones nobody
    // knows by heart, and the reason for looking.
    const remote = formRemote();
    const own = remote ? remote.flagPrefix : "";
    found = offered.filter((f) => own && f.backend === own)
      .concat(offered.filter((f) => !(own && f.backend === own)));
  } else {
    // Names that begin with it first, then anything that mentions it.
    const begins = [];
    const mentions = [];
    for (const flag of offered) {
      const name = flag.name.slice(2);
      if (name.startsWith(typed)) begins.push(flag);
      else if (name.includes(typed) || (flag.description || "").toLowerCase().includes(typed)) {
        mentions.push(flag);
      }
    }
    found = begins.concat(mentions);
  }
  menu.innerHTML = found.length
    ? found.map((flag) =>
        '<button type="button" data-flag="' + esc(flag.name) + '"><b>' + esc(flag.name) + "</b>" +
        (flag.type ? ' <span class="muted">' + esc(flag.type) + "</span>" : "") +
        (flag.backend ? ' <span class="muted">· ' + esc(flag.backend) + "</span>" : "") +
        "<small>" + esc(flag.description) + "</small></button>").join("")
    : '<p class="muted">' + (every || !formRemote()
        ? "No flag of this rclone matches."
        : "No flag that applies to this remote matches.") + "</p>";
  menu.classList.remove("hidden");
  menu.scrollTop = 0;
}

function flagChoose(name) {
  const flag = flagNamed(name);
  $("flag-name").value = name;
  $("flag-menu").classList.add("hidden");
  $("flag-value").disabled = !!flag && !flag.takesValue;
  $("flag-value").value = "";
  $("flag-value").placeholder = flag && flag.takesValue ? flag.type : "takes no value";
  $("flag-help").textContent = flag ? flag.description : "";
  if (flag && flag.takesValue) $("flag-value").focus();
  else $("flag-add").focus();
}

function flagAdd() {
  const name = $("flag-name").value.trim();
  if (!name) return;
  const flag = flagNamed(name);
  if (flags.loaded && !flag) {
    $("flag-help").textContent = name + " is not a flag this rclone has — choose one from the list.";
    flagMenu(true);
    return;
  }
  if (!flag && !name.startsWith("-")) {
    $("flag-help").textContent = "A flag begins with --";
    return;
  }
  const value = $("flag-value").value.trim();
  if (flag && flag.takesValue && !value) {
    $("flag-help").textContent = flag.name + " needs a value: " + flag.type;
    $("flag-value").focus();
    return;
  }

  const rows = parseExtra($("task-extra").value);
  rows.push({
    name: flag ? flag.name : name,
    value: flag && !flag.takesValue ? null : (value || null),
  });
  $("flag-name").value = "";
  $("flag-value").value = "";
  $("flag-value").disabled = true;
  $("flag-value").placeholder = "value";
  $("flag-help").textContent = "";
  writeExtra(rows);
  $("flag-menu").classList.add("hidden");
}

$("flag-name").addEventListener("input", () => {
  // Typing again un-chooses: the value box waits for a flag that takes one.
  const flag = flagNamed($("flag-name").value.trim());
  $("flag-value").disabled = flags.loaded && !(flag && flag.takesValue);
  flagMenu(true);
});
$("flag-name").addEventListener("focus", () => flagMenu(true));
$("flag-name").addEventListener("click", () => flagMenu(true));
$("flag-name").addEventListener("keydown", (event) => {
  if (event.key === "Escape" && !$("flag-menu").classList.contains("hidden")) {
    // Closes the list, not the form.
    event.stopPropagation();
    $("flag-menu").classList.add("hidden");
    return;
  }
  if (event.key !== "Enter") return;
  event.preventDefault();
  const flag = flagNamed($("flag-name").value.trim());
  if (flag && flag.takesValue && !$("flag-value").value) flagChoose(flag.name);
  else flagAdd();
});
$("flag-value").addEventListener("keydown", (event) => {
  if (event.key !== "Enter") return;
  event.preventDefault();
  flagAdd();
});
$("flag-add").addEventListener("click", flagAdd);
$("flag-all").addEventListener("change", () => flagMenu(true));
// A click anywhere else in the form puts the list away.
$("taskbox").addEventListener("mousedown", (event) => {
  if (!event.target.closest("#flag-menu, #flag-name, label:has(#flag-all)")) {
    $("flag-menu").classList.add("hidden");
  }
});

// What only means something for one kind of transfer is greyed for the
// others, as the window does it.
function formRules() {
  const operation = formRead().operation;
  const rule = (id, on) => {
    $(id).disabled = !on;
    const label = $(id).closest("label");
    if (label) label.classList.toggle("off", !on);
  };
  rule("task-timing", operation === "sync");
  rule("task-delete-excluded", operation === "sync");
  rule("task-delete-empty", operation === "move");
}

function formPane(name) {
  for (const b of $("task-tabs").querySelectorAll("button")) {
    b.classList.toggle("on", b.dataset.pane === name);
  }
  for (const pane of $("taskbox").querySelectorAll("section.pane")) {
    pane.classList.toggle("on", pane.dataset.pane === name);
  }
  if (name === "command") formCommand();
}

// The command, asked of the daemon rather than put together here: it is the
// one that will run it, and it adds the options set in the preferences.
async function formCommand() {
  $("task-command").textContent = "…";
  try {
    const answer = await api("POST", "/tasks/preview", formRead());
    $("task-command").textContent =
      answer.status === 200 ? answer.data.command : reasonFrom(answer);
  } catch (e) {
    $("task-command").textContent = "could not reach the daemon";
  }
}

// `preset` is what is already known -- where an upload is going, what a
// download is of. `how` is what the form is told about itself: a title, and
// for one opened from a folder, the folder.
async function openTransfer(type, preset, how) {
  how = how || {};
  form.type = type;
  form.id = how.id || "";
  form.base = how.base || "";
  form.leaf = how.leaf || "";
  form.watch = how.watch || null;
  form.isFolder = preset.isFolder === undefined ? null : !!preset.isFolder;

  let task = preset;
  if (!form.id) {
    // A new one begins where the window's dialog does.
    let defaults = {};
    try {
      const answer = await api("GET", "/tasks/defaults?type=" + type);
      if (answer.status === 200) defaults = answer.data;
    } catch (e) { /* the form still opens, only emptier */ }
    task = Object.assign({}, defaults, preset);
  }

  $("task-title").textContent = how.title ||
    (form.id ? "Edit task" : type === "download" ? "New download task" : "New upload task");
  $("task-where").textContent = type === "download"
    ? "From is a remote, written remote:path. To is a folder on the machine the program runs on — not the one this browser is on, unless they are the same."
    : "From is a file or a folder on the machine the program runs on — not the one this browser is on, unless they are the same. To is a remote, written remote:path.";
  $("task-error").textContent = "";
  $("task-queue").checked = false;

  formFill(task);
  formPane("settings");
  $("taskbox").classList.remove("hidden");
  $("task-" + localEnd()).focus();
  loadFlags();
}

function closeTransfer() {
  $("taskbox").classList.add("hidden");
}

// The chooser, without its dry-run box: here that is one of the buttons.
async function formPick(open) {
  const dry = $("pick-dry").closest("label");
  dry.classList.add("hidden");
  const chosen = await open();
  dry.classList.remove("hidden");
  return chosen;
}

const underName = (folder, name) =>
  name ? folder.replace(/[\\/]+$/, "") + "/" + name : folder;

// The end that is on the machine the program runs on.
async function formBrowseLocal() {
  const upload = form.type === "upload";
  const chosen = await formPick(() => pickLocal(
    upload ? "Upload — choose a file or a folder on the machine the program runs on"
           : "Download — choose a folder on the machine the program runs on",
    "Choose this", upload));
  if (!chosen) return;

  if (!upload) {
    // A folder arrives under its own name, as it does from the window.
    setEnd("dest", underName(chosen.path, form.leaf));
    checkEnds();
    return;
  }
  setEnd("source", chosen.path);
  form.isFolder = !chosen.isFile;
  if (form.base) {
    // And a folder sent lands under its own name too.
    const name = chosen.isFile ? "" : chosen.path.replace(/[\\/]+$/, "").split(/[\\/]/).pop();
    setEnd("dest", name && !form.base.endsWith(":")
      ? form.base + "/" + name
      : form.base + name);
  }
  checkEnds();
}

// The end that is on a remote.
async function formBrowseRemote() {
  const which = remoteEnd();
  const name = $("task-" + which + "-remote").value;
  const known = state.remotes.some((r) => r.name === name);
  const remote = known ? name : (browsing.remote || (state.remotes[0] || {}).name);
  if (!remote) {
    $("task-error").textContent = "there are no remotes to choose from";
    return;
  }
  const chosen = await formPick(() => pickFolder(
    "Choose a folder on a remote", "Choose this", remote,
    known ? $("task-" + which).value.trim() : ""));
  if (!chosen) return;
  setEnd(which, chosen.remote + ":" + chosen.path);
  // Chosen by hand now, so it no longer follows what is being sent.
  if (form.type === "upload") form.base = "";
  checkEnds();
}

$("task-source-browse").addEventListener("click", () =>
  form.type === "upload" ? formBrowseLocal() : formBrowseRemote());
$("task-dest-browse").addEventListener("click", () =>
  form.type === "upload" ? formBrowseRemote() : formBrowseLocal());

for (const id of ["task-source", "task-dest"]) {
  $(id).addEventListener("input", endsChanged);
  $(id + "-remote").addEventListener("change", () => {
    checkEnds();
    drawExtra();
    flagMenu();
  });
}

$("task-tabs").addEventListener("click", (event) => {
  const button = event.target.closest("button[data-pane]");
  if (button) formPane(button.dataset.pane);
});
$("taskbox").addEventListener("change", (event) => {
  if (event.target.name === "task-operation") formRules();
});
$("task-cancel").addEventListener("click", closeTransfer);
$("task-form").addEventListener("submit", (event) => event.preventDefault());

// Dry run and Run: what is on the form, once, with nothing saved -- the
// window's Run with no name. The page had only "Save and Run", so every
// upload left a _tmp_ task behind (2026-10-21).
async function formRunOnce(act) {
  if ($("task-queue").checked) {
    $("task-error").textContent = "the queue holds saved tasks: Save and Run to add this one to it";
    return;
  }
  let started;
  try {
    started = await api("POST", "/tasks/once", Object.assign(formRead(), { dryRun: act === "dry" }));
  } catch (e) {
    $("task-error").textContent = "could not reach the daemon";
    return;
  }
  if (started.status >= 400) {
    $("task-error").textContent = reasonFrom(started);
    return;
  }
  if (form.watch && act === "once" && started.data && started.data.requestId) {
    watching.set(started.data.requestId, form.watch);
  }
  closeTransfer();
  toast(act === "dry" ? "Dry run started, nothing saved — see Jobs" : "Started, nothing saved — see Jobs");
  refresh();
}

// Save and Run, and Save task: the task first, then (for the first) it runs
// or joins the queue.
async function formSubmit(act) {
  $("task-error").textContent = "";
  if (act === "dry" || act === "once") return formRunOnce(act);
  const target = form.id ? "/tasks/" + encodeURIComponent(form.id) : "/tasks";

  let saved;
  try {
    saved = await api(form.id ? "PUT" : "POST", target, formRead());
  } catch (e) {
    $("task-error").textContent = "could not reach the daemon";
    return;
  }
  if (saved.status >= 400) {
    $("task-error").textContent = reasonFrom(saved);
    return;
  }
  // From here it exists. If starting it is refused, pressing again changes
  // this one rather than making a second.
  form.id = saved.data.id;
  $("task-name").value = saved.data.name;

  if (act === "save") {
    closeTransfer();
    toast("Task saved: " + saved.data.name);
    refresh();
    return;
  }

  const queue = act === "run" && $("task-queue").checked;
  let started;
  try {
    started = await api("POST",
      "/tasks/" + encodeURIComponent(form.id) + (queue ? "/enqueue" : "/run"));
  } catch (e) {
    $("task-error").textContent = "saved, but could not reach the daemon to start it";
    return;
  }
  if (started.status >= 400) {
    $("task-error").textContent = "saved, but not started: " + reasonFrom(started);
    refresh();
    return;
  }

  // The folder on screen is read again when a real upload into it ends.
  if (form.watch && act === "run" && started.data && started.data.requestId) {
    watching.set(started.data.requestId, form.watch);
  }
  closeTransfer();
  toast(queue ? "Saved and added to the queue" : "Saved and started — see Jobs");
  refresh();
}

$("taskbox").addEventListener("click", (event) => {
  const button = event.target.closest("button");
  if (!button) return;
  if (button.dataset.act) return formSubmit(button.dataset.act);
  if (button.dataset.flag) return flagChoose(button.dataset.flag);
  if (button.dataset.flagDrop !== undefined) {
    const rows = parseExtra($("task-extra").value);
    rows.splice(Number(button.dataset.flagDrop), 1);
    return writeExtra(rows);
  }
  if (button.dataset.patternAdd) return patternAdd(button.dataset.patternAdd);
  const at = button.dataset.patternDrop || button.dataset.patternUp;
  if (at) {
    const key = at.split(":")[0];
    const index = Number(at.split(":")[1]);
    const lines = patternLines(key);
    const moved = lines.splice(index, 1)[0];
    if (button.dataset.patternUp) lines.splice(index - 1, 0, moved);
    patternWrite(key, lines);
  }
});

// ---- copying and moving ---------------------------------------------------

async function copyOrMove(move) {
  const all = pickedEntries();
  const entry = all[0];
  if (!entry) return;

  const verb = move ? "Move" : "Copy";
  const from = { remote: browsing.remote, path: browsing.path };
  const where = await pickFolder(
    verb + " " + (all.length > 1 ? all.length + " items" : entry.name) + " to…", verb + " here",
    browsing.remote, browsing.path, { move: move });
  if (!where) return;

  // Several: one job each, all to the one place chosen.
  if (all.length > 1) {
    let started = 0;
    for (const one of all) {
      const answer = await api("POST", remoteUrl(move ? "move" : "copy"), Object.assign({
        path: one.path, isDir: one.isDir,
        to: where.path, toRemote: where.remote, dryRun: where.dryRun,
      }, where.more)).catch(() => null);
      if (!answer || answer.status !== 202) {
        toast("stopped at " + one.name + ": " + (answer ? reasonFrom(answer) : "could not reach the daemon") +
              (started ? " — " + started + " started before it" : ""));
        break;
      }
      watching.set(answer.data.requestId, from);
      started += 1;
    }
    if (started === all.length) {
      toast(started + " " + verb.toLowerCase() + (where.dryRun ? " dry runs" : " jobs") + " started — see Jobs");
    }
    return refresh();
  }

  // Started, not finished: this takes as long as the files are large. The
  // Jobs tab shows how it is going, and the folder is read again when it
  // ends if it is still the one on screen.
  let answer;
  try {
    answer = await api("POST", remoteUrl(move ? "move" : "copy"), Object.assign({
      path: entry.path, isDir: entry.isDir,
      to: where.path, toRemote: where.remote, dryRun: where.dryRun,
    }, where.more));
  } catch (e) {
    toast("could not reach the daemon");
    return;
  }
  if (answer.status !== 202) {
    toast(reasonFrom(answer));
    return;
  }

  watching.set(answer.data.requestId, from);
  toast(verb + (where.dryRun ? " (dry run)" : "") + " started — see Jobs");
  refresh();
}

// ---- between this machine and the remote ---------------------------------

// Started and reported the way a copy is. The folder on screen is read again
// when an upload into it ends.
async function startTransfer(operation, body, verb) {
  const from = { remote: browsing.remote, path: browsing.path };
  let answer;
  try {
    answer = await api("POST", remoteUrl(operation), body);
  } catch (e) {
    toast("could not reach the daemon");
    return;
  }
  if (answer.status !== 202) {
    toast(reasonFrom(answer));
    return;
  }
  watching.set(answer.data.requestId, from);
  toast(verb + (body.dryRun ? " (dry run)" : "") + " started — see Jobs");
  refresh();
}

// Both open the form the window opens: everything a transfer can be told,
// and whether to keep it as a task.
$("remote-upload").addEventListener("click", () => {
  const into = browsing.remote + ":" + browsing.path;
  openTransfer("upload", { dest: into }, {
    title: "Upload to " + into,
    base: into,
    watch: { remote: browsing.remote, path: browsing.path },
  });
});

// Several chosen: one folder of the machine the program runs on is asked
// for once, and each is sent there as a download of its own -- what the
// window's Download does with a selection. One alone still opens the whole
// transfer form.
async function downloadMany(all) {
  const where = await pickLocal("Download " + all.length + " items to…", "Download here", false);
  if (!where) return;
  let started = 0;
  for (const one of all) {
    const answer = await api("POST", remoteUrl("download"), {
      path: one.path, isDir: one.isDir, to: where.path, dryRun: where.dryRun,
    }).catch(() => null);
    if (!answer || answer.status !== 202) {
      toast("stopped at " + one.name + ": " + (answer ? reasonFrom(answer) : "could not reach the daemon") +
            (started ? " — " + started + " started before it" : ""));
      return refresh();
    }
    started += 1;
  }
  toast(started + " download" + (started === 1 ? "" : "s") + (where.dryRun ? " (dry run)" : "") +
        " started — see Jobs");
  refresh();
}

$("remote-download").addEventListener("click", () => {
  const several = pickedEntries();
  if (several.length > 1) return downloadMany(several);
  const entry = browsing.entries.find((e) => e.path === browsing.chosen);
  if (!entry) return;
  openTransfer("download",
    { source: browsing.remote + ":" + entry.path, isFolder: entry.isDir }, {
      title: "Download " + entry.name,
      leaf: entry.isDir ? entry.name : "",
    });
});

$("remote-copy").addEventListener("click", () => copyOrMove(false));
$("remote-move").addEventListener("click", () => copyOrMove(true));

// ---- mounting --------------------------------------------------------------

$("remote-mount").addEventListener("click", () => {
  const path = subject();
  const what = browsing.remote + ":" + path;

  showResult("Mount " + what,
    '<p class="muted">Makes this folder appear as a folder or a drive on the ' +
    "machine the program is running on — not on the one this browser is on, " +
    "unless they are the same.</p>" +
    '<p><label>Where: a drive letter such as <b>X:</b> on Windows, or an empty folder' +
      '<input id="mount-point" type="text" placeholder="X:  or  /mnt/films"></label></p>' +
    '<p><label>Cache<select id="mount-cache">' +
      '<option value="off">off — reading only, the least disk used</option>' +
      '<option value="minimal">minimal</option>' +
      '<option value="writes" selected>writes — what most programs need to save files</option>' +
      '<option value="full">full — everything read is kept on disk</option>' +
    "</select></label></p>" +
    '<p><label class="check"><input type="checkbox" id="mount-ro"> Read only</label></p>' +
    '<details><summary>More</summary>' +
      '<p><label>Name the drive is shown by<input id="mount-volume" type="text" placeholder="optional"></label></p>' +
      '<p><label>More rclone options, as a task takes them<input id="mount-extra" type="text" placeholder="--vfs-cache-max-age 2h"></label></p>' +
      '<p><label>Keep it as a task named<input id="mount-save" type="text" placeholder="empty: mount it this once"></label></p>' +
      '<p><label class="check"><input type="checkbox" id="mount-auto"> and mount it every time the program starts</label></p>' +
      '<p><label>A script to run once it is mounted (a file of the machine the program runs on; the administrator only)' +
        '<span class="input-row"><input id="mount-script" type="text" placeholder="/media/scripts/after-mount.sh">' +
        '<button type="button" class="ghost small" id="mount-script-pick">Choose…</button></span></label></p>' +
    "</details>" +
    '<p><button id="mount-go" class="small">Mount</button> ' +
    '<span id="mount-state" class="error"></span></p>');

  $("mount-script-pick").addEventListener("click", async () => {
    const chosen = await pickLocal("The script to run once it is mounted", "Use this file", true);
    if (chosen && chosen.isFile) $("mount-script").value = chosen.path;
  });

  $("mount-go").addEventListener("click", async () => {
    let answer;
    try {
      answer = await api("POST", remoteUrl("mount"), {
        path: path,
        mountPoint: $("mount-point").value,
        cache: $("mount-cache").value,
        readOnly: $("mount-ro").checked,
        volumeName: $("mount-volume").value,
        extra: $("mount-extra").value,
        saveAs: $("mount-save").value,
        autoStart: $("mount-auto").checked,
        script: $("mount-script").value,
      });
    } catch (e) {
      $("mount-state").textContent = "could not reach the daemon";
      return;
    }
    if (answer.status !== 202) {
      $("mount-state").textContent = reasonFrom(answer);
      return;
    }
    $("resultbox").classList.add("hidden");
    // Whether it came up is the job's to say: a mount that fails does so a
    // moment after it starts, and the card in Jobs is where that shows.
    toast("mount started — see Jobs; Stop there unmounts it");
    refresh();
  });
});

// ---- a backup in a few words ------------------------------------------------

// What a person means by a backup, made by the daemon into a task and the
// schedule that runs it. Both are ordinary afterwards.
function openBackup() {
  const week = [["mon", "Mon"], ["tue", "Tue"], ["wed", "Wed"], ["thu", "Thu"],
                ["fri", "Fri"], ["sat", "Sat"], ["sun", "Sun"]];
  const remotes = (state.remotes || []).map((r) => '<option value="' + esc(r.name) + ':">').join("");
  showResult("New backup",
    '<p class="muted">A folder of the machine the program runs on to a remote — or a remote to a folder there — ' +
    "on a schedule. It is made into a task and a schedule you can change afterwards like any other.</p>" +
    '<p><label>What to back up<input id="backup-source" type="text" placeholder="/media/documents  or  gdrive:Documents" list="backup-remotes"></label></p>' +
    '<p><label>Where to<input id="backup-dest" type="text" placeholder="gdrive:Backups/documents" list="backup-remotes"></label></p>' +
    '<datalist id="backup-remotes">' + remotes + "</datalist>" +
    '<p><label class="check"><input type="radio" name="backup-mode" value="mirror" checked> ' +
      "Mirror — the backup is kept the same as the source, so what is deleted there goes here too</label>" +
    '<label class="check"><input type="radio" name="backup-mode" value="keep"> ' +
      "Keep everything — nothing is ever deleted from the backup</label></p>" +
    '<p><label class="check"><input type="checkbox" id="backup-versions" checked> ' +
      "Keep old versions: what is changed or deleted in the backup is moved to a dated folder beside it, not lost</label></p>" +
    '<p>When ' + week.map(([v, l]) =>
      '<label class="check inline"><input type="checkbox" class="backup-day" value="' + v + '" checked> ' + l + "</label>").join(" ") +
      ' at <input id="backup-time" type="time" value="02:00"></p>' +
    '<p><label>Name<input id="backup-name" type="text" placeholder="optional"></label></p>' +
    '<p><button id="backup-go" class="small">Make the backup</button> <span id="backup-state" class="error"></span></p>');

  $("backup-go").addEventListener("click", async () => {
    const days = [...document.querySelectorAll(".backup-day")].filter((c) => c.checked).map((c) => c.value);
    if (!days.length) {
      $("backup-state").textContent = "choose at least one day";
      return;
    }
    const answer = await api("POST", "/backups", {
      name: $("backup-name").value,
      source: $("backup-source").value,
      dest: $("backup-dest").value,
      mirror: document.querySelector('input[name="backup-mode"]:checked').value === "mirror",
      keepVersions: $("backup-versions").checked,
      days: days.length === 7 ? [] : days,
      time: $("backup-time").value || "02:00",
    }).catch(() => null);
    if (!answer) {
      $("backup-state").textContent = "could not reach the daemon";
      return;
    }
    if (answer.status !== 201) {
      $("backup-state").textContent = reasonFrom(answer);
      return;
    }
    closeResult();
    toast("backup made: " + answer.data.task.name + " — Run on its task starts the first one now");
    refresh();
  });
}

// ---- serving ---------------------------------------------------------------

// A folder offered to other programs -- a file manager, a TV, another
// machine -- on a port of its own, for as long as the job runs.
$("remote-serve").addEventListener("click", () => {
  const entry = browsing.entries.find((e) => e.path === browsing.chosen);
  const path = entry && entry.isDir ? entry.path : browsing.path;
  const what = browsing.remote + ":" + path;
  const protocols = (state.system.serveProtocols || []).length
    ? state.system.serveProtocols
    : [{ protocol: "webdav", defaultPort: 8081 }];
  const label = { webdav: "WebDAV — file managers, Windows, macOS, phones",
                  http: "HTTP — a browser, read only by nature",
                  ftp: "FTP", sftp: "SFTP" };

  showResult("Serve " + what,
    '<p class="muted">Offers this folder to other programs on a port of its own, ' +
    "from the machine the program runs on, until you stop it in Jobs.</p>" +
    '<p><label>As<select id="serve-protocol">' +
      protocols.map((p) => '<option value="' + esc(p.protocol) + '" data-port="' + p.defaultPort + '">' +
        esc(label[p.protocol] || p.protocol) + "</option>").join("") +
    "</select></label></p>" +
    '<p><label>Port<input id="serve-port" type="number" min="1" max="65535" value="' +
      protocols[0].defaultPort + '"></label></p>' +
    '<p><label class="check"><input type="checkbox" id="serve-everyone"> ' +
      "Other machines may reach it too — needs a user and a password</label></p>" +
    '<p><label class="check"><input type="checkbox" id="serve-ro" checked> Read only</label></p>' +
    '<p><label>User<input id="serve-user" type="text" autocomplete="off"></label></p>' +
    '<p><label>Password<input id="serve-pass" type="password" autocomplete="new-password"></label></p>' +
    '<p><button id="serve-go" class="small">Serve</button> ' +
    '<span id="serve-state" class="error"></span></p>');

  $("serve-protocol").addEventListener("change", (e) => {
    $("serve-port").value = e.target.selectedOptions[0].dataset.port;
  });
  $("serve-go").addEventListener("click", async () => {
    let answer;
    try {
      answer = await api("POST", remoteUrl("serve"), {
        path: path,
        protocol: $("serve-protocol").value,
        port: Number($("serve-port").value) || 0,
        everyone: $("serve-everyone").checked,
        readOnly: $("serve-ro").checked,
        user: $("serve-user").value,
        password: $("serve-pass").value,
      });
    } catch (e) {
      $("serve-state").textContent = "could not reach the daemon";
      return;
    }
    if (answer.status !== 202) {
      $("serve-state").textContent = reasonFrom(answer);
      return;
    }
    $("resultbox").classList.add("hidden");
    toast("serving on port " + answer.data.port + " — the address is on its card in Jobs");
    refresh();
  });
});

// ---- how a remote is set up -------------------------------------------------
//
// Read-only for now: what the remote is set up with, from rclone.conf, with
// every secret left out by the daemon before it is sent. Changing it comes
// next (docs/REMOTE-CONFIG-UI.md, R3 and R4).

$("remote-settings").addEventListener("click", async () => {
  const remote = browsing.remote;
  showResult("Settings of " + remote + ":", "<p>reading…</p>");
  let answer;
  try {
    answer = await api("GET", "/remotes/" + encodeURIComponent(remote) + "/config");
  } catch (e) {
    $("result-body").innerHTML = "<p>could not reach the daemon</p>";
    return;
  }
  if (answer.status !== 200) {
    $("result-body").innerHTML = '<p class="error">' + esc(reasonFrom(answer)) + "</p>";
    return;
  }
  const c = answer.data;
  const row = (s) =>
    "<tr" + (s.advanced ? ' class="advanced"' : "") + ">" +
      "<td><code>" + esc(s.name) + "</code>" +
        (s.help ? '<br><span class="muted">' + esc(s.help) + "</span>" : "") + "</td>" +
      "<td>" + (s.secret
        ? '<span class="muted">set — not shown</span>'
        : esc(s.value) +
          (s.default && s.value === s.default ? ' <span class="muted">(the default)</span>' : "")) +
      "</td>" +
      "<td>" + (s.advanced ? '<span class="tag">advanced</span>' : "") +
        (s.unknown ? '<span class="tag">not described by this rclone</span>' : "") + "</td>" +
    "</tr>";
  $("result-body").innerHTML =
    "<p><b>" + esc(c.type) + "</b>" + (c.description ? " — " + esc(c.description) : "") + "</p>" +
    (c.described ? "" : '<p class="muted">The kinds of remote have not been read from rclone yet, ' +
      "so help and defaults are missing; secrets are still kept out by their names. Ask again in a moment.</p>") +
    "<table><thead><tr><th>Setting</th><th>Value</th><th></th></tr></thead><tbody>" +
      (c.settings || []).map(row).join("") + "</tbody></table>" +
    '<p class="muted">Passwords, tokens and anything rclone marks sensitive are never sent to this page. ' +
    "Changing its settings from here comes next; for now, rclone config.</p>" +
    '<p><button id="remote-edit-config" class="small">Edit settings…</button> ' +
    '<button id="remote-rename-config" class="ghost small">Rename this remote…</button> ' +
    '<button id="remote-delete-config" class="danger small">Delete this remote…</button></p>' +
    '<p id="remote-config-error" class="error"></p>';

  $("remote-edit-config").addEventListener("click", () => {
    closeResult();
    openRemoteForm(c);
  });

  $("remote-rename-config").addEventListener("click", async () => {
    const to = await askText("New name for " + remote + ":\n\n" +
      "Saved tasks on it are changed to the new name.", remote);
    if (!to || to === remote) return;
    const result = await api("PUT", "/remotes/" + encodeURIComponent(remote) + "/config", { name: to });
    if (result.status !== 200) {
      $("remote-config-error").textContent = reasonFrom(result);
      return;
    }
    closeResult();
    const moved = result.data.tasks || [];
    toast(remote + ": is now " + to + ":" +
          (moved.length ? " — " + moved.length + " task(s) changed with it" : ""));
    browsing.remote = to;
    refresh();
    browse(to, "");
  });

  $("remote-delete-config").addEventListener("click", async () => {
    if (!await askYes("Delete the remote " + remote + ": from rclone.conf?\n\n" +
                 "Its files are not touched — they are on the remote — but this program " +
                 "and rclone will no longer know how to reach them.")) return;
    let result = await api("DELETE", "/remotes/" + encodeURIComponent(remote));
    if (result.status === 409 && result.data && result.data.code === "used_by_tasks") {
      if (!await askYes("These saved tasks use " + remote + ":\n\n  " +
                   result.data.tasks.join("\n  ") +
                   "\n\nDelete the remote anyway? The tasks are kept, and will not run until changed.")) return;
      result = await api("DELETE", "/remotes/" + encodeURIComponent(remote) + "?force=1");
    }
    if (result.status !== 200) {
      $("remote-config-error").textContent = reasonFrom(result);
      return;
    }
    closeResult();
    toast(remote + ": deleted from rclone.conf");
    browsing.remote = "";
    refresh();
  });
});

// ---- uploading from this computer -------------------------------------------
//
// Files from the machine this browser is on, sent to the daemon one at a
// time: it sets each down as it arrives and moves it up to the remote as a
// transfer, which then shows in Jobs. Dropped folders keep their shape.

const uploading = { list: [], busy: false };

function drawUploads() {
  const box = $("uploads");
  box.classList.toggle("hidden", !uploading.list.length);
  box.innerHTML = uploading.list.map((u) => {
    const done = u.size ? Math.min(100, (u.sent / u.size) * 100) : 100;
    return '<div class="row"><span class="name" title="' + esc(u.target) + '">' + esc(u.label) + "</span>" +
      '<span class="bar"><span style="width:' + done.toFixed(1) + '%"></span></span>' +
      '<span class="muted">' + esc(u.state) + "</span></div>";
  }).join("") +
  (uploading.list.some((u) => u.finished)
    ? '<div class="row"><span class="grow"></span><button class="ghost small" id="uploads-clear">Clear finished</button></div>'
    : "");
  const clear = $("uploads-clear");
  if (clear) {
    clear.addEventListener("click", () => {
      uploading.list = uploading.list.filter((u) => !u.finished);
      drawUploads();
    });
  }
}

function sendOne(u) {
  return new Promise((resolve) => {
    const xhr = new XMLHttpRequest();
    xhr.open("POST", at("api/v1/remotes/" + encodeURIComponent(u.remote) + "/receive") + "?path=" +
             encodeURIComponent(u.folder) + "&name=" + encodeURIComponent(u.file.name));
    if (secret) xhr.setRequestHeader("Authorization", "Bearer " + secret);
    xhr.setRequestHeader("Content-Type", "application/octet-stream");
    xhr.upload.onprogress = (e) => {
      u.sent = e.loaded;
      u.state = bytes(e.loaded) + " of " + bytes(u.size);
      drawUploads();
    };
    xhr.onload = () => {
      let data = {};
      try { data = JSON.parse(xhr.responseText); } catch (e) { /* said below */ }
      u.finished = true;
      if (xhr.status === 202) {
        u.sent = u.size;
        u.state = "received — going up, see Jobs";
        // The folder is read again when its upload ends, if still on screen.
        if (data.requestId) watching.set(data.requestId, { remote: u.remote, path: u.folder });
      } else {
        u.state = (data && data.error) || ("refused (" + xhr.status + ")");
      }
      drawUploads();
      resolve();
    };
    xhr.onerror = () => {
      u.finished = true;
      u.state = "the connection was lost";
      drawUploads();
      resolve();
    };
    xhr.send(u.file);
  });
}

async function sendQueued() {
  if (uploading.busy) return;
  uploading.busy = true;
  for (;;) {
    const next = uploading.list.find((u) => !u.started);
    if (!next) break;
    next.started = true;
    next.state = "sending";
    drawUploads();
    await sendOne(next);
    refresh();
  }
  uploading.busy = false;
}

// `files` are {file, relative}: relative is the folder inside the drop it
// came from, "" for a file on its own.
function queueUploads(files) {
  const remote = browsing.remote;
  const base = browsing.path;
  for (const { file, relative } of files) {
    const folder = [base, relative].filter(Boolean).join("/");
    uploading.list.push({
      file: file, remote: remote, folder: folder, size: file.size, sent: 0,
      label: (relative ? relative + "/" : "") + file.name,
      target: remote + ":" + (folder ? folder + "/" : "") + file.name,
      state: "waiting",
    });
  }
  drawUploads();
  sendQueued();
}

// A dropped folder, walked for its files.
function walkEntry(entry, relative, into) {
  return new Promise((resolve) => {
    if (entry.isFile) {
      entry.file((file) => { into.push({ file: file, relative: relative }); resolve(); },
                 () => resolve());
      return;
    }
    const reader = entry.createReader();
    const all = [];
    const more = () => reader.readEntries(async (batch) => {
      if (!batch.length) {
        const inside = relative ? relative + "/" + entry.name : entry.name;
        for (const child of all) await walkEntry(child, inside, into);
        resolve();
        return;
      }
      all.push(...batch);
      more();
    }, () => resolve());
    more();
  });
}

$("remote-upload-local").addEventListener("click", () => $("upload-files").click());
$("upload-files").addEventListener("change", () => {
  const picked = Array.from($("upload-files").files).map((f) => ({ file: f, relative: "" }));
  $("upload-files").value = "";
  if (picked.length) queueUploads(picked);
});

const dropTarget = $("listing");
dropTarget.addEventListener("dragover", (event) => {
  if (!browsing.remote || !event.dataTransfer || !event.dataTransfer.types.includes("Files")) return;
  event.preventDefault();
  dropTarget.classList.add("dropping");
});
dropTarget.addEventListener("dragleave", () => dropTarget.classList.remove("dropping"));
dropTarget.addEventListener("drop", async (event) => {
  dropTarget.classList.remove("dropping");
  if (!browsing.remote || !event.dataTransfer) return;
  event.preventDefault();
  const found = [];
  const items = Array.from(event.dataTransfer.items || []);
  const entries = items.map((i) => (i.webkitGetAsEntry ? i.webkitGetAsEntry() : null));
  if (entries.some(Boolean)) {
    for (const entry of entries) if (entry) await walkEntry(entry, "", found);
  } else {
    for (const f of Array.from(event.dataTransfer.files || [])) found.push({ file: f, relative: "" });
  }
  if (found.length) queueUploads(found);
});

// ---- making a remote, or changing one --------------------------------------
//
// The fields come from GET /providers/{type}: rclone's own description of
// the backend. Options rclone marks advanced are behind a link, ones it hides
// are not offered, and anything that is a password or sensitive is a
// password field that is sent only if something is typed into it.

const remoteForm = { editing: null, provider: null, shown: {}, providers: [], question: null, made: "" };

// The kinds of remote rclone has. Just after the program starts it is still
// asking rclone, and says so ("loaded": false) with an empty list: asked
// again each second while the form is open, rather than taking the empty
// list for the answer -- a form with no kinds in it, and nothing to say why
// (2026-10-21, the light container just started).
async function loadProviderList() {
  if (remoteForm.providers.length) return remoteForm.providers;
  for (let tries = 0; tries < 30; tries++) {
    const answer = await api("GET", "/providers").catch(() => null);
    if (answer && answer.status === 200 && (answer.data.loaded || (answer.data.providers || []).length)) {
      remoteForm.providers = answer.data.providers || [];
      return remoteForm.providers;
    }
    if ($("remotebox").classList.contains("hidden")) return remoteForm.providers; // closed meanwhile
    $("remote-form-type").innerHTML = "<option>reading the kinds of remote from rclone…</option>";
    await new Promise((resolve) => setTimeout(resolve, 1000));
  }
  $("remote-form-about").textContent =
    "rclone has not said what kinds of remote it has. Cancel, and open this again in a moment.";
  return remoteForm.providers;
}

function drawProviderList() {
  const typed = $("remote-form-filter").value.trim().toLowerCase();
  const select = $("remote-form-type");
  const was = select.value;
  select.innerHTML = remoteForm.providers
    .filter((p) => !typed || p.name.includes(typed) || (p.description || "").toLowerCase().includes(typed))
    .map((p) => '<option value="' + esc(p.name) + '">' + esc(p.name) +
      (p.description ? " — " + esc(p.description) : "") + "</option>").join("");
  if (was) select.value = was;
}

// One field, made from one option.
function remoteField(option, current, isSet) {
  const id = "rf-" + option.name;
  const first = (option.help || "").split("\n")[0];
  const label = '<span class="' + (option.required ? "need" : "") + '"><code>' + esc(option.name) + "</code></span>" +
    '<span class="muted" title="' + esc(option.help || "") + '">' + esc(first) +
    (option.default ? " · default " + esc(option.default) : "") + "</span>";
  const value = current === undefined || current === null ? "" : String(current);
  const secret = option.password || option.sensitive;

  let input;
  if (option.type === "bool") {
    const on = value ? value === "true" : option.default === "true";
    input = '<input type="checkbox" id="' + id + '"' + (on ? " checked" : "") + ">";
    return '<label class="check">' + input + " " + label + "</label>";
  }
  if (option.exclusive && option.examples && option.examples.length) {
    input = '<select id="' + id + '">' +
      (option.required ? "" : '<option value="">' + (option.default ? "default (" + esc(option.default) + ")" : "not set") + "</option>") +
      option.examples.map((e) => '<option value="' + esc(e.value) + '"' + (e.value === value ? " selected" : "") + ">" +
        esc(e.value) + (e.help ? " — " + esc(e.help.split("\n")[0]) : "") + "</option>").join("") + "</select>";
  } else if (secret) {
    input = '<input id="' + id + '" type="password" autocomplete="new-password" placeholder="' +
      (isSet ? "set — type to replace it" : "") + '">';
  } else {
    const list = option.examples && option.examples.length ? id + "-list" : "";
    input = '<input id="' + id + '" type="' + (option.type === "int" ? "number" : "text") +
      '" spellcheck="false" value="' + esc(value) + '" placeholder="' + esc(option.default || "") + '"' +
      (list ? ' list="' + list + '"' : "") + ">" +
      (list ? '<datalist id="' + list + '">' + option.examples.map((e) =>
        '<option value="' + esc(e.value) + '">' + esc((e.help || "").split("\n")[0]) + "</option>").join("") + "</datalist>" : "");
  }
  return "<label>" + label + input + "</label>";
}

async function drawRemoteFields() {
  const type = remoteForm.editing ? remoteForm.editing.type : $("remote-form-type").value;
  remoteForm.provider = null;
  // No kind chosen: nothing to sign in to. Left as it was, the sign-in of
  // the kind chosen the last time the form was open stayed on show.
  $("remote-form-signin").classList.add("hidden");
  $("remote-form-fields").innerHTML = "";
  $("remote-form-more").innerHTML = "";
  $("remote-form-advanced").classList.add("hidden");
  $("remote-form-about").textContent = "";
  if (!type) return;

  const answer = await api("GET", "/providers/" + encodeURIComponent(type));
  if (answer.status !== 200) {
    $("remote-form-about").textContent = reasonFrom(answer);
    return;
  }
  const provider = answer.data;
  remoteForm.provider = provider;
  const signsIn = provider.options.some((o) => o.name === "token");
  $("remote-form-about").textContent = provider.description || provider.name;
  $("remote-form-signin").classList.toggle("hidden", !signsIn);
  $("remote-form-token").value = "";
  if (signsIn) {
    $("remote-form-signin-title").textContent = remoteForm.editing
      ? "Sign in again (only if it has stopped working)"
      : "Sign in";
    $("remote-form-authorize").textContent = 'rclone authorize "' + provider.name + '"';
  }

  const now = {};
  const set = {};
  for (const s of (remoteForm.editing && remoteForm.editing.settings) || []) {
    now[s.name] = s.secret ? undefined : s.value;
    set[s.name] = true;
  }
  remoteForm.shown = now;
  // The token is the paste box above, not a field: it is a page of JSON
  // that rclone hands over, not something anybody types.
  const offered = provider.options.filter((o) => !o.hidden && o.name !== "token");
  const plain = offered.filter((o) => !o.advanced);
  const more = offered.filter((o) => o.advanced);
  $("remote-form-fields").innerHTML = plain.map((o) => remoteField(o, now[o.name], set[o.name])).join("");
  $("remote-form-more").innerHTML = more.map((o) => remoteField(o, now[o.name], set[o.name])).join("");
  if (more.length) {
    // Shown at once when one of them is already set: hiding a setting the
    // remote has would make the form lie about it.
    const anySet = more.some((o) => set[o.name]);
    $("remote-form-more").classList.toggle("hidden", !anySet);
    $("remote-form-advanced").textContent = (anySet ? "Hide" : "Show") + " " + more.length + " advanced options";
    $("remote-form-advanced").classList.remove("hidden");
  }
}

// What is sent: for a new remote, everything filled in; for a change, only
// what differs from what it has -- and a secret only if something was typed.
function readRemoteFields() {
  const settings = {};
  const pasted = $("remote-form-token").value.trim();
  if (pasted && !$("remote-form-signin").classList.contains("hidden")) {
    settings.token = pasted; // the daemon finds the token in what was pasted
  }
  for (const option of remoteForm.provider.options) {
    const el = $("rf-" + option.name);
    if (!el) continue;
    const before = remoteForm.shown[option.name];
    let value;
    if (el.type === "checkbox") {
      value = el.checked ? "true" : "false";
      const was = before !== undefined && before !== "" ? before : option.default || "false";
      if (value === was) continue;
    } else {
      value = el.value;
      if (option.password || option.sensitive) {
        if (!value) continue; // left alone: kept as it is
      } else if (remoteForm.editing ? value === (before || "") : value === "") {
        continue;
      }
    }
    settings[option.name] = value;
  }
  return settings;
}

// rclone's question, shown in place of the fields until it is answered.
function showQuestion(question) {
  remoteForm.question = question;
  const asking = !!question;
  for (const id of ["remote-form-fields", "remote-form-more", "remote-form-advanced",
                    "remote-form-signin", "remote-form-type-wrap"]) {
    $(id).classList.toggle("hidden", asking || (id === "remote-form-type-wrap" && !!remoteForm.editing));
  }
  $("remote-form-question").classList.toggle("hidden", !asking);
  $("remote-form-name").disabled = asking;
  $("remote-form-save").textContent = asking ? "Answer" : "Save";
  $("remote-form-cancel").textContent = asking ? "Leave the rest" : "Cancel";
  if (!asking) return;

  $("remote-form-q-name").textContent = question.name || "";
  // Nothing asked: rclone said only what went wrong with the last answer.
  $("remote-form-q-help").textContent = question.name ? question.help || "" : "Answer to go on: rclone asks again.";
  $("remote-form-q-error").textContent = question.error || "";
  const examples = question.examples || [];
  // What rclone offers is a list to choose from, whether or not it holds to
  // it. As a box with the first one typed in, the rest were never seen:
  // onedrive's drives, the first of which may be one that does not work
  // (2026-10-21). Not held to, "Other…" opens a box to type into.
  const offered = examples.some((e) => e.value === question.default);
  const typed = !question.exclusive && !offered && question.default ? question.default : "";
  const box = '<input id="remote-form-q-text" type="' + (question.password ? "password" : "text") +
    '" spellcheck="false" value="' + esc(examples.length ? typed : question.default || "") + '"' +
    (examples.length && !typed ? ' class="hidden"' : "") + ">";
  $("remote-form-q-input").innerHTML = !question.name ? ""
    : examples.length
      ? '<select id="remote-form-q-choice">' + examples.map((e) =>
          '<option value="' + esc(e.value) + '"' + (e.value === question.default ? " selected" : "") + ">" +
          esc(e.value) + (e.help ? " — " + esc(e.help.split("\n")[0]) : "") + "</option>").join("") +
          (question.exclusive ? "" : '<option value="" data-other=""' + (typed ? " selected" : "") + ">Other…</option>") +
          "</select>" + (question.exclusive ? "" : box)
      : box;
  const choice = $("remote-form-q-choice");
  if (choice) {
    choice.addEventListener("change", () => {
      const other = choice.selectedOptions[0] && choice.selectedOptions[0].hasAttribute("data-other");
      $("remote-form-q-text").classList.toggle("hidden", !other);
      if (other) $("remote-form-q-text").focus();
    });
  }
}

// What the person answered: the choice, or what they typed under "Other…".
function questionAnswer() {
  const choice = $("remote-form-q-choice");
  const other = choice && choice.selectedOptions[0] && choice.selectedOptions[0].hasAttribute("data-other");
  if (choice && !other) return choice.value;
  return $("remote-form-q-text") ? $("remote-form-q-text").value : "";
}

async function openRemoteForm(editing) {
  remoteForm.editing = editing || null;
  remoteForm.made = "";
  showQuestion(null);
  $("remote-form-name").disabled = false;
  $("remote-form-title").textContent = editing ? "Settings of " + editing.name + ":" : "New remote";
  $("remote-form-name").value = editing ? editing.name : "";
  $("remote-form-type-wrap").classList.toggle("hidden", !!editing);
  $("remote-form-error").textContent = "";
  $("remote-form-save").disabled = false;
  $("remote-form-filter").value = "";
  $("remotebox").classList.remove("hidden");
  if (!editing) {
    $("remote-form-type").innerHTML = "<option>reading…</option>";
    await loadProviderList();
    drawProviderList();
    $("remote-form-type").value = "";
  }
  drawRemoteFields();
}

$("remote-form-filter").addEventListener("input", drawProviderList);
$("remote-form-type").addEventListener("change", drawRemoteFields);
$("remote-form-advanced").addEventListener("click", () => {
  const more = $("remote-form-more");
  more.classList.toggle("hidden");
  $("remote-form-advanced").textContent = $("remote-form-advanced").textContent
    .replace(/^(Show|Hide)/, more.classList.contains("hidden") ? "Show" : "Hide");
});
$("remote-form-cancel").addEventListener("click", () => {
  $("remotebox").classList.add("hidden");
  if (remoteForm.question) {
    toast("Saved as far as it went; the rest is rclone config's");
    refresh();
  }
});
$("remote-form-authorize-copy").addEventListener("click", async () => {
  try {
    await navigator.clipboard.writeText($("remote-form-authorize").textContent);
    toast("copied");
  } catch (e) {
    toast("select it and copy it");
  }
});

// The answer to rclone's question, and whatever it asks next.
async function answerQuestion() {
  const name = remoteForm.made;
  const result = questionAnswer();
  $("remote-form-save").disabled = true;
  const answer = await api("POST", "/remotes/" + encodeURIComponent(name) + "/answer",
                           { state: remoteForm.question.state, result: result });
  $("remote-form-save").disabled = false;
  if (answer.status !== 200) {
    $("remote-form-q-error").textContent = reasonFrom(answer);
    return;
  }
  if (answer.data.question) {
    showQuestion(answer.data.question);
    return;
  }
  showQuestion(null);
  $("remotebox").classList.add("hidden");
  toast("Finished " + name + ":");
  refresh();
  browse(name, "");
}
$("remote-form").addEventListener("submit", async (event) => {
  event.preventDefault();
  $("remote-form-error").textContent = "";
  if (remoteForm.question) return answerQuestion();
  if (!remoteForm.provider) {
    $("remote-form-error").textContent = "choose a kind of remote first";
    return;
  }
  const name = $("remote-form-name").value.trim();
  const settings = readRemoteFields();
  const editing = remoteForm.editing;
  const body = editing
    ? Object.assign({ settings: settings }, name !== editing.name ? { name: name } : {})
    : { name: name, type: remoteForm.provider.name, settings: settings };
  if (editing && !Object.keys(settings).length && name === editing.name) {
    $("remotebox").classList.add("hidden");
    return; // nothing changed
  }

  $("remote-form-save").disabled = true;
  let answer;
  try {
    answer = editing
      ? await api("PUT", "/remotes/" + encodeURIComponent(editing.name) + "/config", body)
      : await api("POST", "/remotes", body);
  } catch (e) {
    answer = { status: 0, data: { error: "could not reach the daemon" } };
  }
  $("remote-form-save").disabled = false;
  if (answer.status !== 200 && answer.status !== 201) {
    $("remote-form-error").textContent = reasonFrom(answer);
    return;
  }
  const now = name || (editing && editing.name);
  if (answer.data.question) {
    // Saved; rclone has a question before it is finished.
    remoteForm.made = now;
    showQuestion(answer.data.question);
    refresh();
    return;
  }
  $("remotebox").classList.add("hidden");
  toast((editing ? "Saved " : "Made ") + now + ":");
  refresh();
  if (!editing || now !== editing.name) browse(now, "");
});

// ---- streaming --------------------------------------------------------------
//
// A file of a remote, played here or given an address a player can open.
// The address is one of this same server's, so wherever the page can be
// reached the stream can be, with no second port to open.

const streamUrl = (path) => location.origin + at(path);

const MEDIA = /\.(mkv|mp4|m4v|avi|mov|webm|ts|m2ts|wmv|flv|mpg|mpeg|mp3|flac|m4a|aac|ogg|opus|wav)$/i;

function saveText(name, text, type) {
  const link = document.createElement("a");
  link.href = URL.createObjectURL(new Blob([text], { type: type }));
  link.download = name;
  document.body.appendChild(link);
  link.click();
  link.remove();
  setTimeout(() => URL.revokeObjectURL(link.href), 1000);
}

// A playlist: what a player opens when it is handed a file rather than an
// address. Opening the .m3u starts whatever plays media on that machine.
function playlist(items) {
  return "#EXTM3U\n" + items.map((item) =>
    "#EXTINF:-1," + item.name + "\n" + item.url + "\n").join("");
}

// The player. `items` is what there is to play -- one file, or the media of
// a folder -- and `requestId` is the job, so it can be stopped from here.
function showStream(title, items, requestId, idleSeconds) {
  if (!items.length) {
    showResult("Streaming " + title, '<p class="muted">There are no files in this folder to play.</p>');
    return;
  }

  showResult("Streaming " + title,
    '<video id="stream-player" class="player" controls autoplay playsinline></video>' +
    '<p id="stream-cannot" class="error"></p>' +
    (items.length > 1
      ? '<div id="stream-items" class="pick-list">' + items.map((item, i) =>
          '<button type="button" data-play="' + i + '">' + esc(item.name) + "</button>").join("") + "</div>"
      : "") +
    '<p class="muted">Or in a player of your own — in VLC: Media → Open Network ' +
    "Stream. The address works until the stream is stopped, and anyone who " +
    "has it can play this while it does." +
    (idleSeconds
      ? " It stops by itself when nobody has played it for " +
        Math.round(idleSeconds / 60) + " minutes."
      : "") + "</p>" +
    '<p><input id="stream-address" type="text" readonly></p>' +
    '<p><button id="stream-copy" class="ghost small">Copy address</button> ' +
      '<button id="stream-m3u" class="ghost small">Download .m3u</button> ' +
      '<button id="stream-stop" class="danger small">Stop the stream</button></p>');

  const player = $("stream-player");
  let now = 0;

  const play = (index) => {
    now = index;
    $("stream-cannot").textContent = "";
    $("stream-address").value = items[index].url;
    player.src = items[index].url;
    player.play().catch(() => { /* autoplay refused; the controls are there */ });
    const list = $("stream-items");
    if (list) {
      for (const b of list.querySelectorAll("button")) {
        b.classList.toggle("on", Number(b.dataset.play) === index);
      }
    }
  };

  // A browser plays what it has a decoder for, which is less than a player
  // does: MP4 and WebM nearly always, MKV sometimes, and the sound of some
  // films not at all. Said, with what to do about it, rather than left as a
  // black box.
  player.addEventListener("error", () => {
    $("stream-cannot").textContent =
      "This browser cannot play this file. It is still being served — open the address below in VLC or another player.";
  });
  player.addEventListener("ended", () => {
    if (now + 1 < items.length) play(now + 1);
  });
  if ($("stream-items")) {
    $("stream-items").addEventListener("click", (event) => {
      const button = event.target.closest("button[data-play]");
      if (button) {
        event.stopPropagation();
        play(Number(button.dataset.play));
      }
    });
  }

  $("stream-address").addEventListener("focus", (e) => e.target.select());
  $("stream-copy").addEventListener("click", async () => {
    try {
      await navigator.clipboard.writeText($("stream-address").value);
      toast("address copied");
    } catch (e) {
      // No clipboard without HTTPS on anything but this machine itself.
      $("stream-address").focus();
      toast("select the address and copy it — this browser will not do it for a page served this way");
    }
  });
  $("stream-m3u").addEventListener("click", () =>
    saveText(title.replace(/[\\/:*?"<>|]+/g, "_") + ".m3u", playlist(items), "audio/x-mpegurl"));
  $("stream-stop").addEventListener("click", async () => {
    if (await command("POST", "/jobs/" + encodeURIComponent(requestId) + "/stop")) {
      closeResult();
      toast("stream stopped");
      refresh();
    }
  });

  play(0);
}

// What a folder's stream holds: the media in it, or failing any, every
// file. Read from the same listing the page shows.
async function streamItems(remote, folder, path) {
  let answer;
  try {
    answer = await api("GET", "/remotes/" + encodeURIComponent(remote) +
                       "/ls?path=" + encodeURIComponent(folder));
  } catch (e) {
    return [];
  }
  if (answer.status !== 200) return [];
  const files = (answer.data.entries || []).filter((e) => !e.isDir)
    .sort((a, b) => a.name.localeCompare(b.name, undefined, { numeric: true }));
  const media = files.filter((e) => MEDIA.test(e.name));
  return (media.length ? media : files).map((e) => ({
    name: e.name,
    url: streamUrl(path + encodeURIComponent(e.name)),
  }));
}

// rclone takes a moment to come up after the job starts, and a player that
// asks before then is told the stream is not answering. So the page waits
// until it is, for a few seconds, before it hands the address to anything.
async function streamReady(path) {
  for (let tries = 0; tries < 30; ++tries) {
    try {
      const answer = await fetch(at(path), { method: "HEAD" });
      if (answer.status !== 502) return;
    } catch (e) { /* tried again */ }
    await new Promise((resolve) => setTimeout(resolve, 300));
  }
}

$("remote-stream").addEventListener("click", async () => {
  const entry = browsing.entries.find((e) => e.path === browsing.chosen);
  const remote = browsing.remote;
  const path = entry ? entry.path : browsing.path;
  const isDir = entry ? entry.isDir : true;

  let answer;
  try {
    answer = await api("POST", remoteUrl("stream"), { path: path, isDir: isDir });
  } catch (e) {
    toast("could not reach the daemon");
    return;
  }
  if (answer.status !== 202) {
    toast(reasonFrom(answer));
    return;
  }
  const started = answer.data;
  toast("starting the stream…");
  refresh();
  await streamReady(started.path);

  const items = isDir
    ? await streamItems(remote, path, started.path)
    : [{ name: entry.name, url: streamUrl(started.path) }];
  showStream(remote + ":" + path, items, started.requestId, started.stopsWhenIdleFor);
});

// From a stream's card: the player again.
async function reopenStream(requestId) {
  const job = state.jobs.find((j) => j.requestId === requestId);
  if (!job || !job.stream) return;
  const at = job.source.indexOf(":");
  const folder = job.stream.path.endsWith("/");
  const items = folder
    ? await streamItems(job.source.slice(0, at), job.source.slice(at + 1), job.stream.path)
    : [{ name: job.source.slice(at + 1).split("/").pop(), url: streamUrl(job.stream.path) }];
  showStream(job.source, items, requestId, job.stream.stopsWhenIdleFor);
}

// ---- comparing two folders, and saving a listing --------------------------

$("remote-check").addEventListener("click", async () => {
  const path = subject();
  const what = browsing.remote + ":" + path;
  const other = await pickFolder(
    "Compare " + what + " with…", "Compare with this folder", browsing.remote, "", null, true);
  if (!other) return;

  const query = "?path=" + encodeURIComponent(path) +
    (other.local
      ? "&toLocal=" + encodeURIComponent(other.path)
      : "&to=" + encodeURIComponent(other.path) + "&toRemote=" + encodeURIComponent(other.remote));
  const title = "Check " + what + " against " +
    (other.local ? other.path + " on this machine" : other.remote + ":" + other.path);

  showResult(title, '<p class="muted">comparing… this reads every file on both sides</p>');
  let answer;
  try {
    answer = await api("GET", "/remotes/" + encodeURIComponent(browsing.remote) + "/check" + query);
  } catch (e) {
    showResult(title, '<p class="error">could not reach the daemon</p>');
    return;
  }
  if (answer.status !== 200) {
    showResult(title, '<pre class="error">' + esc(reasonFrom(answer)) + "</pre>");
    return;
  }

  // A difference is an answer, not a failure, and is said as one.
  const d = answer.data;
  showResult(title,
    "<p>" + (d.matched
      ? '<span class="tag finished">the same</span>'
      : '<span class="tag error">' + d.differences + " difference(s)</span>") +
    (typeof d.matching === "number" ? "  " + d.matching + " matching file(s)" : "") + "</p>" +
    "<pre>" + esc(d.output) + "</pre>");
});

$("remote-export").addEventListener("click", () => {
  const path = subject();
  const what = browsing.remote + ":" + path;

  showResult("Export a list of " + what,
    '<p class="muted">Every file under this folder, as a file to keep.</p>' +
    '<p><select id="export-format">' +
      '<option value="csv">name, modified, size (CSV)</option>' +
      '<option value="txt">names only</option>' +
    "</select></p>" +
    '<p><label>How many levels down (0 for all)' +
      '<input id="export-depth" type="number" min="0" value="0"></label></p>' +
    '<p><button id="export-go" class="small">Download</button> ' +
    '<span id="export-state" class="muted"></span></p>');

  $("export-go").addEventListener("click", async () => {
    const format = $("export-format").value;
    $("export-state").textContent = "listing… this can take a while";

    // Fetched with the header and then handed over as a file. A plain link
    // would be simpler and would need the secret in its address.
    let response;
    try {
      response = await fetch(
        at("api/v1/remotes/" + encodeURIComponent(browsing.remote) + "/export") +
          "?path=" + encodeURIComponent(path) + "&format=" + format +
          "&maxDepth=" + encodeURIComponent($("export-depth").value || "0"),
        { headers: { "Authorization": "Bearer " + secret } });
    } catch (e) {
      $("export-state").textContent = "could not reach the daemon";
      return;
    }
    if (response.status !== 200) {
      let why = "the daemon answered " + response.status;
      try { why = (await response.json()).error || why; } catch (e) { /* as it is */ }
      $("export-state").textContent = why;
      return;
    }

    const blob = await response.blob();
    const link = document.createElement("a");
    link.href = URL.createObjectURL(blob);
    link.download = (browsing.remote + "-" + (path || "root")).replace(/[^A-Za-z0-9._-]+/g, "_") + "." + format;
    document.body.appendChild(link);
    link.click();
    link.remove();
    URL.revokeObjectURL(link.href);
    $("export-state").textContent = "saved " + bytes(blob.size);
  });
});

// ---- the ones that change something other than a name or a place ---------

// A command whose output is its result, shown in the result box.
async function run(title, path, body, draw) {
  showResult(title, '<p class="muted">running…</p>');
  let answer;
  try {
    answer = await api("POST", path, body);
  } catch (e) {
    showResult(title, '<p class="error">could not reach the daemon</p>');
    return false;
  }
  if (answer.status !== 200) {
    showResult(title, '<pre class="error">' + esc(reasonFrom(answer)) + "</pre>");
    return false;
  }
  showResult(title, draw(answer.data));
  return true;
}

const remoteUrl = (operation) =>
  "/remotes/" + encodeURIComponent(browsing.remote) + "/" + operation;

$("remote-link").addEventListener("click", async () => {
  const entry = browsing.entries.find((e) => e.path === browsing.chosen);
  if (!entry) return;

  // Said before it is done, because it cannot be seen afterwards: nothing in
  // a listing shows that a file has been shared.
  const what = browsing.remote + ":" + entry.path;
  if (!await askYes("Make a public link to\n\n" + what +
               "\n\n? Anybody who has the link will be able to open it.")) {
    return;
  }

  run("Public link for " + what, remoteUrl("link"), { path: entry.path }, (d) =>
    d.url
      ? '<p><input type="text" readonly value="' + esc(d.url) + '"></p>' +
        '<p class="muted">Select it and copy. Anybody with this address can open the file.</p>'
      : "<pre>" + esc(d.output || "rclone gave no address") + "</pre>");
});

$("remote-cleanup").addEventListener("click", async () => {
  // The window's own wording, because what this does is not obvious from its
  // name and differs from one backend to another.
  if (!await askYes("Clean up remote " + browsing.remote + ": ?\n\n" +
               "This empties the trash, or deletes old versions of files, " +
               "depending on what the backend supports. Files removed this " +
               "way cannot be recovered.\n\n" +
               "It does not touch files you can currently see.")) {
    return;
  }
  run("Cleanup of " + browsing.remote + ":", remoteUrl("cleanup"), {}, (d) =>
    '<p>Done.</p><pre>' + esc(d.output || "") + "</pre>");
});

$("remote-dedupe").addEventListener("click", () => {
  const path = subject();
  const what = browsing.remote + ":" + path;
  const modes = [
    ["skip", "skip — remove identical copies, leave the rest"],
    ["newest", "newest — keep the newest of each"],
    ["oldest", "oldest — keep the oldest of each"],
    ["largest", "largest — keep the largest of each"],
    ["smallest", "smallest — keep the smallest of each"],
    ["first", "first — keep the first of each"],
    ["rename", "rename — keep them all, under different names"],
  ];

  showResult("Duplicates under " + what,
    '<p class="muted">Files that share a name in one folder. Try it as a dry ' +
    "run first: it says what would be done and does none of it.</p>" +
    '<p><select id="dedupe-mode">' + modes.map((m) =>
      '<option value="' + m[0] + '">' + esc(m[1]) + "</option>").join("") +
    "</select></p>" +
    '<p><button id="dedupe-dry" class="small">Dry run</button> ' +
    '<button id="dedupe-run" class="danger small">Run for real</button></p>');

  const go = async (dryRun) => {
    const mode = $("dedupe-mode").value;
    if (!dryRun && !await askYes("Run dedupe (" + mode + ") on\n\n" + what +
                            "\n\nfor real? Files it removes do not come back.")) {
      return;
    }
    run((dryRun ? "Dry run: duplicates under " : "Duplicates under ") + what,
        remoteUrl("dedupe"), { path: path, mode: mode, dryRun: dryRun }, (d) =>
      "<pre>" + esc(d.output || "nothing was reported") + "</pre>")
      .then((done) => { if (done && !dryRun) browse(browsing.remote, browsing.path); });
  };
  $("dedupe-dry").addEventListener("click", () => go(true));
  $("dedupe-run").addEventListener("click", () => go(false));
});

// ---- a job's log ----------------------------------------------------------

async function openLog(requestId) {
  logFor = requestId;
  $("logbox").classList.remove("hidden");
  $("log-title").textContent = "Log · " + requestId;
  $("log-body").textContent = "reading…";

  const answer = await api(
    "GET", "/jobs/" + encodeURIComponent(requestId) + "/log?tail=1000");
  $("log-body").textContent =
    answer.status === 200 ? (answer.data || "(the log is empty)")
                          : reasonFrom(answer);
}

$("log-close").addEventListener("click", () => $("logbox").classList.add("hidden"));
$("log-refresh").addEventListener("click", () => openLog(logFor));

// ---- what the buttons do --------------------------------------------------

document.addEventListener("click", async (event) => {
  const button = event.target.closest("button");
  if (!button) return;

  const d = button.dataset;
  const task = (id, suffix) => "/tasks/" + encodeURIComponent(id) + suffix;

  if (d.log) return openLog(d.log);
  if (d.historyOlder !== undefined) return historyOlder();
  if (d.askCancel !== undefined) return closeResult();
  if (d.taskOpen) return openTask(d.taskOpen);
  if (d.jobOpen) return openJob(d.jobOpen);
  if (d.runOpen) return openRun(d.runOpen);
  if (d.stream) return reopenStream(d.stream);
  if (d.copyText !== undefined) {
    try {
      await navigator.clipboard.writeText(d.copyText);
      toast("copied " + d.copyText);
    } catch (e) {
      // No clipboard without HTTPS on anything but this machine itself.
      await ask({ title: "Copy it from here", value: d.copyText, readOnly: true, noCancel: true, yes: "Done" });
    }
    return;
  }
  if (d.speed) {
    const job = state.jobs.find((j) => j.requestId === d.speed);
    const rate = await askRate(job ? '"' + job.info + '"' : "this transfer");
    if (rate === null) return;
    const answer = await api("POST", "/jobs/" + encodeURIComponent(d.speed) + "/bandwidth", { rate: rate });
    if (answer.status !== 200) return toast(reasonFrom(answer));
    toast("now " + (answer.data.rate === "off" ? "not limited" : "limited to " + answer.data.rate + "/s"));
    return refresh();
  }
  if (d.speedAll !== undefined) {
    const rate = await askRate("every running transfer");
    if (rate === null) return;
    const answer = await api("POST", "/bandwidth", { rate: rate });
    if (answer.status !== 200) return toast(reasonFrom(answer));
    toast(answer.data.changed + " of " + answer.data.of + " running transfers " +
          (rate === "off" ? "no longer limited" : "limited to " + rate + "/s each"));
    return refresh();
  }
  if (d.remoteNew !== undefined) return openRemoteForm(null);
  if (d.remote) return browse(d.remote, "");
  if (d.go !== undefined) return browse(browsing.remote, d.go);

  if (d.run && (await command("POST", task(d.run, "/run")))) return refresh();
  if (d.dry && (await command("POST", task(d.dry, "/run?dryRun=1")))) return refresh();
  if (d.resync && (await command("POST", task(d.resync, "/run"), { resync: true }))) return refresh();
  if (d.watch) {
    const asked = await askText("Run it once its folder has been quiet for how many seconds?\n\n" +
      "Everything in the folder now counts as already sent.", "30");
    if (asked === null) return;
    if (await command("POST", task(d.watch, "/watch"), { quietSeconds: Number(asked) || 30 })) {
      toast("watching — a change is queued once the folder is quiet");
      return refresh();
    }
    return;
  }
  if (d.unwatch && (await command("DELETE", task(d.unwatch, "/watch")))) return refresh();
  if (d.enqueue && (await command("POST", task(d.enqueue, "/enqueue")))) return refresh();

  if (d.newTask) return openTransfer(d.newTask, {});
  if (d.newBackup !== undefined) return openBackup();
  if (d.edit) {
    const found = state.tasks.find((t) => t.id === d.edit);
    if (found) openTransfer(found.type, found, { id: found.id, title: "Edit task — " + found.name });
    return;
  }
  if (d.forget) {
    const found = state.tasks.find((t) => t.id === d.forget);
    if (!await askYes("Delete the task " + (found ? found.name : d.forget) + "?\n\n" +
                 "A task that has a schedule cannot be deleted until the schedule is.")) return;
    if (await command("DELETE", task(d.forget, ""))) refresh();
    return;
  }

  if (d.stop) {
    const job = state.jobs.find((j) => j.requestId === d.stop);
    const verb = job && job.kind === "mount" ? "Unmount " : "Stop ";
    if (!await askYes(verb + (job ? job.info : d.stop) + "?")) return;
    if (await command("POST", "/jobs/" + encodeURIComponent(d.stop) + "/stop")) refresh();
    return;
  }

  if (d.queueMove) {
    if (await command("POST", "/queue/" + encodeURIComponent(d.queueMove) + "/move", { to: d.to })) refresh();
    return;
  }
  if (d.queueClear !== undefined) {
    const waiting = state.queue.filter((e) => !e.running).length;
    if (!await askYes("Take all " + waiting + " waiting tasks out of the queue?\n\n" +
                 "One that is running is left to finish; the tasks themselves are kept.")) return;
    if (await command("POST", "/queue/clear")) refresh();
    return;
  }
  if (button.id === "queue-toggle-2") {
    const to = state.system.queueRunning ? "/queue/pause" : "/queue/start";
    if (await command("POST", to)) refresh();
    return;
  }

  if (d.unqueue) {
    if (await command("DELETE", "/queue/" + encodeURIComponent(d.unqueue))) refresh();
    return;
  }

  if (d.schedNew !== undefined) {
    const task = state.tasks.find((t) => t.id === d.schedNew);
    return openSchedule(task ? { taskId: task.id } : {},
                        task ? "Schedule " + task.name : "New schedule");
  }
  if (d.schedEdit) {
    const found = state.schedules.find((s) => s.id === d.schedEdit);
    if (found) openSchedule(found, "Edit schedule — " + found.name);
    return;
  }
  if (d.schedSwitch) {
    const found = state.schedules.find((s) => s.id === d.schedSwitch);
    if (found && (await command("POST", "/schedules/" + encodeURIComponent(found.id) +
                                (found.active ? "/disable" : "/enable")))) refresh();
    return;
  }
  if (d.schedDrop) {
    const found = state.schedules.find((s) => s.id === d.schedDrop);
    if (!await askYes("Delete the schedule " + (found ? found.name : d.schedDrop) + "?\n\n" +
                 "The task it runs is kept.")) return;
    if (await command("DELETE", "/schedules/" + encodeURIComponent(d.schedDrop))) refresh();
    return;
  }
  if (d.scheduler) {
    if (await command("POST", "/scheduler/" + d.scheduler)) refresh();
    return;
  }

  if (d.fire) {
    if (await command("POST", "/schedules/" + encodeURIComponent(d.fire) + "/run")) refresh();
    return;
  }

  if (button.id === "queue-toggle") {
    const to = state.system.queueRunning ? "/queue/pause" : "/queue/start";
    if (await command("POST", to)) refresh();
    return;
  }

  if (button.id === "theme-toggle") {
    const now = document.documentElement.getAttribute("data-theme") === "light"
      ? "dark" : "light";
    localStorage.setItem(THEME_KEY, now);
    applyTheme(now);
    return;
  }

  if (d.tab) {
    showTab(d.tab);
    setAddress(d.tab === "remotes" && browsing.remote ? remotesAddress() : "#/" + d.tab, true);
  }
});

function showTab(name) {
  tab = name;
  if (tab === "api") drawApi();
  if (tab === "settings") drawSettings();
  if (tab === "machines") drawMachines();
  // The tab bar's own buttons: the transfer form has a bar of its own.
  for (const b of document.querySelectorAll("#tabs button")) {
    b.classList.toggle("on", b.dataset.tab === tab);
  }
  for (const section of document.querySelectorAll(".tab")) {
    section.classList.toggle("on", section.id === "tab-" + tab);
  }
}

// ---- the address of what is on screen -------------------------------------
//
// Every tab has one, and so do a remote's folder and a run in full:
//   #/jobs   #/history   #/history/<requestId>   #/remotes/<remote>/<path>
// so a place can be kept, sent, opened in another tab and gone back to, and
// the browser's Back and Forward walk the tabs and folders as they were seen.

const TABS = ["remotes", "jobs", "queue", "tasks", "schedules", "history", "settings", "machines", "api"];

function remotesAddress() {
  const parts = ["remotes", browsing.remote].concat(browsing.path ? browsing.path.split("/") : []);
  return "#/" + parts.map(encodeURIComponent).join("/");
}

// Changes the address without the page acting on it: the page is already
// where it says. A step the browser's Back can return to when `step`.
function setAddress(hash, step) {
  if (location.hash === hash) return;
  try {
    if (step) history.pushState(null, "", hash);
    else history.replaceState(null, "", hash);
  } catch (e) {
    /* a page opened from a file, say: the address is not this page's to set */
  }
}

// The page made to show what the address says.
function route() {
  const parts = location.hash.replace(/^#\/?/, "").split("/").filter((p) => p !== "")
    .map((p) => { try { return decodeURIComponent(p); } catch (e) { return p; } });
  const name = TABS.includes(parts[0]) ? parts[0] : "remotes";
  showTab(name);
  // Back from something in full is back to its list: the box goes with it.
  if (!parts[1] || name === "remotes") {
    if (!$("resultbox").classList.contains("hidden") && routedBox) closeResult();
  }
  if (name === "remotes" && parts[1]) {
    const path = parts.slice(2).join("/");
    if (parts[1] !== browsing.remote || path !== browsing.path) browse(parts[1], path, true);
  }
  if (name === "history" && parts[1]) openRun(parts[1], true);
  if (name === "tasks" && parts[1]) openTask(parts[1], true);
  if (name === "jobs" && parts[1]) openJob(parts[1], true);
}

window.addEventListener("popstate", route);

// ---- start ----------------------------------------------------------------

function start() {
  $("gate").classList.add("hidden");
  $("app").classList.remove("hidden");
  // The hub's front page is its machines, once there are any: opened at
  // its root with no place asked for, that is where it starts (H5).
  const machinesKnown = loadMachines();
  const firstPlace = () => {
    if (BASE === "/" && !location.hash.replace(/^#\/?/, "") && machines && machines.length) {
      setAddress("#/machines");
    }
    route();
  };
  refresh().then(() => machinesKnown, () => machinesKnown).then(firstPlace, firstPlace);
  listen();

  // Slowly, for the things no event announces: the next run of a schedule
  // moves with the clock, not with anything that happens here.
  setInterval(refresh, 30000);
}

$("language").addEventListener("change", (event) => {
  try { localStorage.setItem("rb.language", event.target.value); } catch (e) { /* private window */ }
  location.reload(); // every word on the page, said again
});

(async function () {
  startTheme();
  await startLanguage();
  await readAuth();
  if (await secretWorks()) start();
  else showGate(secret ? "that no longer works" : "");
})();
