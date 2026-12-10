// server/web/admin.js — 智游管理员控制台前后端交互逻辑（纯原生 ES2020，零依赖）
(() => {
  const TOKEN_KEY = "ts_admin_token_v1";
  const BASE_KEY = "ts_admin_base_v1";

  const state = {
    token: localStorage.getItem(TOKEN_KEY) || "",
    baseUrl: localStorage.getItem(BASE_KEY) || "",
    me: null,
    activeView: "dashboard",
    users: [],
    comments: [],
    words: [],
    diaries: [],
  };

  const VIEW_META = {
    dashboard: ["运营总览", "实时掌握用户活跃、封禁状态、评论审核与违禁词拦截情况"],
    users: ["用户数据与封禁管理", "查阅全部用户画像、收藏与足迹明细，支持封禁、禁言、解封、角色与口令治理"],
    comments: ["评论审核与治理", "实时封禁屏蔽或彻底删除违规评论，支持全站违禁词一键扫描处置"],
    words: ["评论区违禁词管理", "设置评论区违禁词，支持「禁止发布」与「自动替换为 ***」双策略及实时测试"],
    diaries: ["游记内容管理", "查看全站游记热度与评论概况，支持下架删除违规游记"],
    logs: ["管理员操作审计日志", "不可篡改记录每一次登录、封禁、删评与违禁词变更，支持一键导出备份"],
  };

  const ACTION_LABELS = {
    admin_login: "管理员登录",
    ban_user: "封禁账号",
    mute_user: "禁言账号",
    unban_user: "解除处罚",
    set_role: "调整角色",
    reset_password: "重置口令",
    delete_user: "删除账号",
    hide_comment: "屏蔽评论",
    restore_comment: "恢复评论",
    delete_comment: "删除评论",
    scan_comments: "全站扫描",
    add_banned_word: "新增违禁词",
    update_banned_word: "修改违禁词",
    delete_banned_word: "删除违禁词",
    delete_diary: "删除游记",
    export_snapshot: "导出快照",
  };

  const $ = (sel) => document.querySelector(sel);
  const $$ = (sel) => Array.from(document.querySelectorAll(sel));

  function esc(str) {
    return String(str ?? "")
      .replace(/&/g, "&amp;")
      .replace(/</g, "&lt;")
      .replace(/>/g, "&gt;")
      .replace(/"/g, "&quot;");
  }

  function fmtTime(ts) {
    if (!ts || Number(ts) <= 0) return "—";
    const d = new Date(Number(ts) * 1000);
    const pad = (n) => String(n).padStart(2, "0");
    return `${d.getFullYear()}-${pad(d.getMonth() + 1)}-${pad(d.getDate())} ${pad(d.getHours())}:${pad(d.getMinutes())}`;
  }

  function toast(msg, kind = "ok") {
    const el = document.createElement("div");
    el.className = `toast ${kind}`;
    el.textContent = msg;
    $("#toastStack").appendChild(el);
    setTimeout(() => el.remove(), 3200);
  }

  function apiBase() {
    const custom = (state.baseUrl || "").trim().replace(/\/+$/, "");
    if (custom) return custom;
    const origin = window.location.origin;
    if (!origin || origin === "null" || window.location.protocol === "file:") {
      return "http://127.0.0.1:8710";
    }
    return origin;
  }

  async function api(method, path, body = null) {
    const headers = {};
    if (state.token) headers["Authorization"] = `Bearer ${state.token}`;
    if (body !== null) headers["Content-Type"] = "application/json";
    let res;
    try {
      res = await fetch(`${apiBase()}${path}`, {
        method,
        headers,
        body: body !== null ? JSON.stringify(body) : undefined,
      });
    } catch (_) {
      throw new Error(`无法连接后端服务（${apiBase()}），请先运行「启动管理员前后端.bat」或 python server/server.py`);
    }
    const data = await res.json().catch(() => ({}));
    if (!res.ok) {
      if (res.status === 401 && path !== "/api/admin/login") {
        signOut("登录会话已过期，请重新输入管理员账号密码");
      }
      throw new Error(data.error || `请求失败 (HTTP ${res.status})`);
    }
    return data;
  }

  // ---------- 登录 / 会话 ----------
  function showLogin(errMsg = "") {
    $("#loginView").classList.remove("hidden");
    $("#appView").classList.add("hidden");
    $("#serverBaseInput").value = state.baseUrl;
    const errEl = $("#loginError");
    if (errMsg) {
      errEl.textContent = errMsg;
      errEl.classList.remove("hidden");
    } else {
      errEl.classList.add("hidden");
    }
  }

  function showApp() {
    $("#loginView").classList.add("hidden");
    $("#appView").classList.remove("hidden");
    const name = state.me?.name || "admin";
    $("#adminNameLabel").textContent = name;
    $("#adminAvatar").textContent = name.slice(0, 1).toUpperCase();
  }

  function signOut(notice = "") {
    state.token = "";
    state.me = null;
    localStorage.removeItem(TOKEN_KEY);
    showLogin(notice);
  }

  async function handleLoginSubmit(ev) {
    ev.preventDefault();
    const errEl = $("#loginError");
    errEl.classList.add("hidden");
    const username = $("#loginUsername").value.trim();
    const password = $("#loginPassword").value;
    const customBase = $("#serverBaseInput").value.trim().replace(/\/+$/, "");
    state.baseUrl = customBase;
    localStorage.setItem(BASE_KEY, customBase);

    const btn = $("#loginSubmitBtn");
    btn.disabled = true;
    btn.textContent = "正在验证管理员身份...";
    try {
      const resp = await api("POST", "/api/admin/login", { name: username, password });
      state.token = resp.token;
      state.me = resp.user;
      localStorage.setItem(TOKEN_KEY, state.token);
      $("#loginPassword").value = "";
      showApp();
      toast(`欢迎回来，管理员 ${state.me.name}`);
      await switchView("dashboard");
    } catch (err) {
      errEl.textContent = err.message;
      errEl.classList.remove("hidden");
    } finally {
      btn.disabled = false;
      btn.textContent = "验证并进入管理员模式";
    }
  }

  async function switchView(view) {
    state.activeView = view;
    $$(".nav-item").forEach((b) => b.classList.toggle("active", b.dataset.view === view));
    $$(".view-pane").forEach((p) => p.classList.toggle("active", p.id === `view-${view}`));
    const [title, sub] = VIEW_META[view] || ["管理后台", ""];
    $("#viewTitle").textContent = title;
    $("#viewSubtitle").textContent = sub;
    await loadCurrentView();
  }

  async function loadCurrentView() {
    try {
      if (state.activeView === "dashboard") await loadDashboard();
      else if (state.activeView === "users") await loadUsers();
      else if (state.activeView === "comments") await loadComments();
      else if (state.activeView === "words") await loadBannedWords();
      else if (state.activeView === "diaries") await loadDiaries();
      else if (state.activeView === "logs") await loadLogs();
    } catch (err) {
      toast(err.message, "err");
    }
  }

  // ---------- 1. Dashboard ----------
  async function loadDashboard() {
    const data = await api("GET", "/api/admin/dashboard");
    const s = data.summary;
    const cards = [
      { val: s.totalUsers, label: "总注册用户", sub: `正常 ${s.activeUsers} · 管理员 ${s.adminUsers}`, color: "#2563eb" },
      { val: `${s.bannedUsers} / ${s.mutedUsers}`, label: "封禁 / 禁言账号", sub: "实时拦截登录与评论权限", color: "#dc2626" },
      { val: s.totalDiaries, label: "社区游记总数", sub: "云端同步共享游记库", color: "#0891b2" },
      { val: `${s.totalComments}`, label: "评论总数", sub: `已封禁屏蔽 ${s.hiddenComments} 条`, color: "#7c3aed" },
      { val: s.bannedWordsCount, label: "评论区违禁词", sub: `累计拦截/替换 ${s.bannedWordHits} 次`, color: "#d97706" },
      { val: s.adminUsers, label: "系统管理员", sub: "支持多管理员协同治理", color: "#059669" },
    ];
    $("#kpiGrid").innerHTML = cards
      .map(
        (c) => `<div class="kpi-card" style="--accent:${c.color}">
          <div class="kpi-value">${esc(c.val)}</div>
          <div class="kpi-label">${esc(c.label)}</div>
          <div class="kpi-sub">${esc(c.sub)}</div>
        </div>`
      )
      .join("");

    const tw = data.topBannedWords || [];
    $("#topWordsList").innerHTML = tw.length
      ? tw
          .map(
            (w) => `<div class="mini-item">
              <div><strong>${esc(w.word)}</strong> <span class="muted">· ${esc(w.category)}</span></div>
              <div>
                <span class="badge ${w.mode === "block" ? "badge-block" : "badge-mask"}">${w.mode === "block" ? "禁发" : "打码"}</span>
                <strong style="margin-left:8px;">命中 ${w.hitCount} 次</strong>
              </div>
            </div>`
          )
          .join("")
      : `<div class="muted">暂无违禁词记录</div>`;

    const logs = data.recentLogs || [];
    $("#recentLogsList").innerHTML = logs.length
      ? logs
          .map(
            (l) => `<div class="mini-item">
              <div><strong>${esc(l.adminName)}</strong> · ${esc(ACTION_LABELS[l.action] || l.action)}
                <div class="muted">${esc(l.detail)}</div>
              </div>
              <span class="muted">${fmtTime(l.createdAt)}</span>
            </div>`
          )
          .join("")
      : `<div class="muted">暂无操作日志</div>`;
  }

  // ---------- 2. 用户数据与封禁 ----------
  async function loadUsers() {
    const q = encodeURIComponent($("#userSearchInput").value.trim());
    const st = encodeURIComponent($("#userStatusFilter").value);
    const role = encodeURIComponent($("#userRoleFilter").value);
    const data = await api("GET", `/api/admin/users?q=${q}&status=${st}&role=${role}`);
    state.users = data.users || [];

    const tbody = $("#usersTbody");
    if (!state.users.length) {
      tbody.innerHTML = `<tr><td colspan="7" class="muted" style="text-align:center;padding:28px;">没有匹配的用户记录</td></tr>`;
      return;
    }

    tbody.innerHTML = state.users
      .map((u) => {
        const statusBadge =
          u.status === "banned"
            ? `<span class="badge badge-banned">🚫 已封禁</span>`
            : u.status === "muted"
            ? `<span class="badge badge-muted">🔇 已禁言</span>`
            : `<span class="badge badge-active">● 正常</span>`;
        const reasonLine =
          u.status !== "active"
            ? `<div class="sub-line">${esc(u.banReason || "违规处罚")}${u.banUntil ? " · 截止 " + fmtTime(u.banUntil) : " · 永久"}</div>`
            : "";
        const tagsHtml = (u.interests || []).slice(0, 4).map((t) => `<span class="tag-chip">#${esc(t)}</span>`).join("");
        const isSelf = state.me && state.me.uid === u.uid;
        return `<tr>
          <td><strong>#${u.uid}</strong></td>
          <td>
            <strong>${esc(u.name)}</strong>${isSelf ? ' <span class="muted">(当前)</span>' : ""}
            <div>${tagsHtml || '<span class="muted">暂无兴趣标签</span>'}</div>
          </td>
          <td><span class="badge ${u.role === "admin" ? "badge-admin" : "badge-user"}">${u.role === "admin" ? "管理员" : "普通用户"}</span></td>
          <td>${statusBadge}${reasonLine}</td>
          <td>
            <div class="muted">收藏 ${u.favoriteCount} · 足迹 ${u.historyCount}</div>
            <div class="muted">游记 ${u.diaryCount} · 评论 ${u.commentCount}</div>
          </td>
          <td class="muted">${fmtTime(u.lastLoginAt || u.createdAt)}</td>
          <td>
            <div class="action-group">
              <button class="btn btn-xs btn-primary" data-act="inspect-user" data-uid="${u.uid}">查看数据</button>
              ${
                !isSelf
                  ? u.status === "active"
                    ? `<button class="btn btn-xs btn-danger" data-act="open-ban" data-uid="${u.uid}" data-name="${esc(u.name)}">封禁/禁言</button>`
                    : `<button class="btn btn-xs btn-success" data-act="unban-user" data-uid="${u.uid}">解封</button>
                       <button class="btn btn-xs btn-warn" data-act="open-ban" data-uid="${u.uid}" data-name="${esc(u.name)}">改处罚</button>`
                  : ""
              }
              ${
                !isSelf
                  ? `<button class="btn btn-xs btn-secondary" data-act="toggle-role" data-uid="${u.uid}" data-role="${u.role}">${u.role === "admin" ? "降权" : "设管"}</button>`
                  : ""
              }
              <button class="btn btn-xs btn-secondary" data-act="reset-pwd" data-uid="${u.uid}" data-name="${esc(u.name)}">改密</button>
              ${
                !isSelf
                  ? `<button class="btn btn-xs btn-secondary" style="color:#b91c1c;" data-act="del-user" data-uid="${u.uid}" data-name="${esc(u.name)}">删除</button>`
                  : ""
              }
            </div>
          </td>
        </tr>`;
      })
      .join("");
  }

  async function openUserDrawer(uid) {
    try {
      const data = await api("GET", `/api/admin/users/${uid}`);
      const u = data.user;
      $("#drawerTitle").textContent = `用户 #${u.uid} · ${u.name}`;
      $("#drawerSub").textContent = `角色：${u.role === "admin" ? "管理员" : "普通用户"} · 状态：${u.status} · 注册于 ${fmtTime(u.createdAt)}`;

      const interests = (u.interests || []).map((t) => `<span class="tag-chip">#${esc(t)}</span>`).join("") || '<span class="muted">无</span>';
      const favs = (u.favoriteRecords || []).map((f) => `<span class="tag-chip">景点 #${f.poiUid}</span>`).join("") || '<span class="muted">暂无收藏</span>';
      const hist = (u.historyRecords || []).length
        ? u.historyRecords
            .map((h) => `<div class="mini-item"><span>景点 UID #${h.poiUid}</span><span class="muted">${fmtTime(h.visitedAt)}</span></div>`)
            .join("")
        : '<div class="muted">暂无浏览足迹</div>';
      const diaries = (u.diaries || []).length
        ? u.diaries
            .map(
              (d) => `<div class="mini-item">
                <div><strong>${esc(d.title)}</strong><div class="muted">📍 ${esc(d.destination)} · 热度 ${d.views} · ★ ${d.avgRating}</div></div>
                <span class="muted">#${d.id}</span>
              </div>`
            )
            .join("")
        : '<div class="muted">暂未发布游记</div>';
      const comments = (u.comments || []).length
        ? u.comments
            .map(
              (c) => `<div class="mini-item">
                <div style="flex:1;">
                  <strong>《${esc(c.diaryTitle)}》</strong>
                  ${c.status === "hidden" ? '<span class="badge badge-banned" style="margin-left:6px;">已屏蔽</span>' : ""}
                  <div style="margin-top:4px;">${esc(c.content)}</div>
                  <div class="muted">${esc(c.date)}</div>
                </div>
                <div class="action-group">
                  ${
                    c.status === "hidden"
                      ? `<button class="btn btn-xs btn-success" data-drawer-act="restore-c" data-cid="${c.id}" data-uid="${u.uid}">恢复</button>`
                      : `<button class="btn btn-xs btn-warn" data-drawer-act="hide-c" data-cid="${c.id}" data-uid="${u.uid}">屏蔽</button>`
                  }
                  <button class="btn btn-xs btn-danger" data-drawer-act="del-c" data-cid="${c.id}" data-uid="${u.uid}">删除</button>
                </div>
              </div>`
            )
            .join("")
        : '<div class="muted">暂无发表评论</div>';

      $("#drawerBody").innerHTML = `
        <div class="detail-section">
          <h4>📋 账号基础档案</h4>
          <div class="detail-kv">
            <div><strong>UID：</strong>#${u.uid}</div>
            <div><strong>状态：</strong>${esc(u.status)}</div>
            <div><strong>注册时间：</strong>${fmtTime(u.createdAt)}</div>
            <div><strong>最近登录：</strong>${fmtTime(u.lastLoginAt)}</div>
            <div style="grid-column:span 2;"><strong>封禁/禁言备注：</strong>${esc(u.banReason || "无")}</div>
          </div>
        </div>
        <div class="detail-section"><h4>🏷 兴趣画像 (${(u.interests || []).length})</h4><div>${interests}</div></div>
        <div class="detail-section"><h4>⭐ 收藏景点明细 (${(u.favoriteRecords || []).length})</h4><div>${favs}</div></div>
        <div class="detail-section"><h4>🧭 浏览足迹 (${(u.historyRecords || []).length})</h4><div class="mini-list">${hist}</div></div>
        <div class="detail-section"><h4>📝 发布的游记 (${(u.diaries || []).length})</h4><div class="mini-list">${diaries}</div></div>
        <div class="detail-section"><h4>💬 发表的全部评论 (${(u.comments || []).length})</h4><div class="mini-list">${comments}</div></div>
      `;
      $("#userDrawerBackdrop").classList.remove("hidden");
    } catch (err) {
      toast(err.message, "err");
    }
  }

  function openBanModal(uid, name) {
    $("#banTargetUid").value = uid;
    $("#banModalTitle").textContent = `封禁 / 禁言账号：${name} (#${uid})`;
    $("#banStatusSelect").value = "banned";
    $("#banDurationSelect").value = "0";
    $("#banReasonInput").value = "";
    $("#banModalBackdrop").classList.remove("hidden");
  }

  // ---------- 3. 评论审核 ----------
  function highlightWords(text, words) {
    let html = esc(text);
    (words || []).forEach((w) => {
      if (!w) return;
      const safe = esc(w).replace(/[.*+?^${}()|[\]\\]/g, "\\$&");
      html = html.replace(new RegExp(safe, "gi"), (m) => `<span class="hit-mark">${m}</span>`);
    });
    return html;
  }

  async function loadComments() {
    const q = encodeURIComponent($("#commentSearchInput").value.trim());
    const st = encodeURIComponent($("#commentStatusFilter").value);
    const data = await api("GET", `/api/admin/comments?q=${q}&status=${st}`);
    state.comments = data.comments || [];

    const tbody = $("#commentsTbody");
    if (!state.comments.length) {
      tbody.innerHTML = `<tr><td colspan="6" class="muted" style="text-align:center;padding:28px;">没有匹配的评论</td></tr>`;
      return;
    }

    tbody.innerHTML = state.comments
      .map((c) => {
        const isHidden = c.status === "hidden";
        const hits = c.matchedBannedWords || [];
        const hitTags = hits.length
          ? `<div style="margin-top:4px;">${hits.map((w) => `<span class="hit-mark">命中: ${esc(w)}</span>`).join(" ")}</div>`
          : "";
        return `<tr>
          <td>
            <strong>#${c.id}</strong>${c.parentId ? ` <span class="muted">↳ 回复#${c.parentId}</span>` : ""}
            <div class="sub-line">《${esc(c.diaryTitle)}》</div>
          </td>
          <td>
            <strong>${esc(c.author || "匿名")}</strong>
            ${c.authorUid ? `<div class="sub-line">UID #${c.authorUid} · ${esc(c.authorStatus)}</div>` : '<div class="sub-line">预置/外部点评</div>'}
          </td>
          <td class="comment-text">
            <div>${highlightWords(c.content, hits)}</div>
            ${hitTags}
            <div class="sub-line">${esc(c.date)} · ${esc(c.source)}</div>
          </td>
          <td class="muted">
            ${c.rating > 0 ? `★ ${c.rating.toFixed(1)}<br/>` : ""}👍 ${c.likes} · 👎 ${c.dislikes}
          </td>
          <td>
            ${
              isHidden
                ? `<span class="badge badge-banned">🚫 已封禁屏蔽</span>
                   <div class="sub-line">${esc(c.moderationReason || "")}</div>`
                : `<span class="badge badge-active">● 正常</span>`
            }
          </td>
          <td>
            <div class="action-group">
              ${
                isHidden
                  ? `<button class="btn btn-xs btn-success" data-cact="restore" data-cid="${c.id}">恢复展示</button>`
                  : `<button class="btn btn-xs btn-warn" data-cact="hide" data-cid="${c.id}">封禁屏蔽</button>`
              }
              <button class="btn btn-xs btn-danger" data-cact="delete" data-cid="${c.id}">彻底删除</button>
              ${
                c.authorUid && (!state.me || c.authorUid !== state.me.uid)
                  ? `<button class="btn btn-xs btn-secondary" data-cact="ban-author" data-uid="${c.authorUid}" data-name="${esc(c.author)}">封禁作者</button>`
                  : ""
              }
            </div>
          </td>
        </tr>`;
      })
      .join("");
  }

  async function runCommentScan(action) {
    if (action !== "preview") {
      const label = action === "hide" ? "批量封禁屏蔽" : "批量自动打码替换为 ***";
      if (!confirm(`确定要对全站触发违禁词的存量评论执行「${label}」吗？`)) return;
    }
    try {
      const res = await api("POST", "/api/admin/comments/scan", { action });
      const banner = $("#scanBanner");
      banner.classList.remove("hidden");
      if (action === "preview") {
        banner.textContent = `🔍 全站扫描完成：共扫描 ${res.scanned} 条正常评论，发现 ${res.matchedCount} 条命中当前违禁词库（已在下方标红高亮）。`;
      } else {
        banner.textContent = `✅ 批量治理完成：共扫描 ${res.scanned} 条，命中 ${res.matchedCount} 条，已处理 ${res.affectedCount} 条评论！`;
        toast(`批量处理 ${res.affectedCount} 条违规评论`);
      }
      await loadComments();
    } catch (err) {
      toast(err.message, "err");
    }
  }

  // ---------- 4. 违禁词管理 ----------
  async function loadBannedWords() {
    const data = await api("GET", "/api/admin/banned-words");
    state.words = data.words || [];
    const tbody = $("#wordsTbody");
    if (!state.words.length) {
      tbody.innerHTML = `<tr><td colspan="7" class="muted" style="text-align:center;padding:24px;">当前词库为空，可在上方添加违禁词</td></tr>`;
      return;
    }
    tbody.innerHTML = state.words
      .map(
        (w) => `<tr>
          <td>#${w.id}</td>
          <td><strong>${esc(w.word)}</strong></td>
          <td>
            <span class="badge ${w.mode === "block" ? "badge-block" : "badge-mask"}" data-wact="toggle-mode" data-wid="${w.id}" data-mode="${w.mode}" title="点击切换拦截/打码策略">
              ${w.mode === "block" ? "🚫 禁止发布 (block)" : "✨ 自动打码 *** (mask)"}
            </span>
          </td>
          <td>${esc(w.category)}</td>
          <td><strong>${w.hitCount}</strong> 次</td>
          <td class="muted">${esc(w.createdBy)} · ${fmtTime(w.createdAt)}</td>
          <td>
            <button class="btn btn-xs btn-danger" data-wact="delete" data-wid="${w.id}" data-word="${esc(w.word)}">删除</button>
          </td>
        </tr>`
      )
      .join("");
  }

  // ---------- 5. 游记管理 ----------
  async function loadDiaries() {
    const q = encodeURIComponent($("#diarySearchInput").value.trim());
    const data = await api("GET", `/api/admin/diaries?q=${q}`);
    state.diaries = data.diaries || [];
    const tbody = $("#diariesTbody");
    if (!state.diaries.length) {
      tbody.innerHTML = `<tr><td colspan="5" class="muted" style="text-align:center;padding:24px;">暂无匹配的游记</td></tr>`;
      return;
    }
    tbody.innerHTML = state.diaries
      .map(
        (d) => `<tr>
          <td><strong>#${d.id}</strong></td>
          <td>
            <strong>${esc(d.title)}</strong>
            <div class="sub-line">${esc(d.contentPreview)}…</div>
          </td>
          <td>📍 ${esc(d.destination)}<div class="sub-line">✍️ ${esc(d.authorName)}</div></td>
          <td class="muted">🔥 ${d.views} · ★ ${d.avgRating} (${d.ratingCount}人)<br/>💬 ${d.commentCount} 评（屏蔽 ${d.hiddenCommentCount}）</td>
          <td>
            <div class="action-group">
              <button class="btn btn-xs btn-danger" data-dact="delete" data-did="${d.id}" data-title="${esc(d.title)}">删除游记</button>
            </div>
          </td>
        </tr>`
      )
      .join("");
  }

  // ---------- 6. 审计日志 ----------
  async function loadLogs() {
    const action = encodeURIComponent($("#logActionFilter").value);
    const data = await api("GET", `/api/admin/logs?limit=150&action=${action}`);
    const logs = data.logs || [];
    const tbody = $("#logsTbody");
    if (!logs.length) {
      tbody.innerHTML = `<tr><td colspan="5" class="muted" style="text-align:center;padding:24px;">暂无审计日志</td></tr>`;
      return;
    }
    tbody.innerHTML = logs
      .map(
        (l) => `<tr>
          <td class="muted">${fmtTime(l.createdAt)}</td>
          <td><strong>${esc(l.adminName)}</strong> <span class="muted">(#${l.adminUid})</span></td>
          <td><span class="badge badge-admin">${esc(ACTION_LABELS[l.action] || l.action)}</span></td>
          <td class="muted">${esc(l.targetType)} ${l.targetId ? "#" + esc(l.targetId) : ""}</td>
          <td>${esc(l.detail)}</td>
        </tr>`
      )
      .join("");
  }

  // ---------- 事件绑定 ----------
  function bindEvents() {
    $("#adminLoginForm").addEventListener("submit", handleLoginSubmit);
    $("#togglePwdBtn").addEventListener("click", () => {
      const inp = $("#loginPassword");
      const show = inp.type === "password";
      inp.type = show ? "text" : "password";
      $("#togglePwdBtn").textContent = show ? "隐藏" : "显示";
    });

    $("#sideNav").addEventListener("click", (e) => {
      const btn = e.target.closest(".nav-item");
      if (btn) switchView(btn.dataset.view);
    });
    document.addEventListener("click", (e) => {
      const jump = e.target.closest("[data-jump]");
      if (jump) switchView(jump.dataset.jump);
    });

    $("#refreshAllBtn").addEventListener("click", () => loadCurrentView().then(() => toast("数据已刷新")));
    $("#logoutBtn").addEventListener("click", () => signOut("已安全退出管理员模式"));

    // 导出 JSON
    $("#exportJsonBtn").addEventListener("click", async () => {
      try {
        const snap = await api("GET", "/api/admin/export");
        const blob = new Blob([JSON.stringify(snap, null, 2)], { type: "application/json" });
        const url = URL.createObjectURL(blob);
        const a = document.createElement("a");
        a.href = url;
        a.download = `travel_admin_backup_${Date.now()}.json`;
        a.click();
        URL.revokeObjectURL(url);
        toast("已导出完整运营数据 JSON 备份");
      } catch (err) {
        toast(err.message, "err");
      }
    });

    // 用户筛选与行操作
    $("#userFilterBtn").addEventListener("click", loadUsers);
    $("#userSearchInput").addEventListener("keydown", (e) => e.key === "Enter" && loadUsers());
    $("#usersTbody").addEventListener("click", async (e) => {
      const btn = e.target.closest("[data-act]");
      if (!btn) return;
      const act = btn.dataset.act;
      const uid = Number(btn.dataset.uid);
      const name = btn.dataset.name || `#${uid}`;
      try {
        if (act === "inspect-user") {
          await openUserDrawer(uid);
        } else if (act === "open-ban") {
          openBanModal(uid, name);
        } else if (act === "unban-user") {
          await api("POST", `/api/admin/users/${uid}/ban`, { status: "active", reason: "", durationHours: 0 });
          toast(`已解除用户 #${uid} 的封禁/禁言状态`);
          await loadUsers();
        } else if (act === "toggle-role") {
          const nextRole = btn.dataset.role === "admin" ? "user" : "admin";
          await api("POST", `/api/admin/users/${uid}/role`, { role: nextRole });
          toast(`已将用户 #${uid} 角色调整为 ${nextRole === "admin" ? "管理员" : "普通用户"}`);
          await loadUsers();
        } else if (act === "reset-pwd") {
          const pwd = prompt(`为用户「${name}」(#${uid}) 设置新口令（至少 4 位）：`);
          if (!pwd) return;
          await api("POST", `/api/admin/users/${uid}/reset-password`, { newPassword: pwd });
          toast(`已重置用户「${name}」的登录口令`);
        } else if (act === "del-user") {
          if (!confirm(`确定永久删除用户「${name}」(#${uid}) 吗？该操作不可恢复！`)) return;
          await api("DELETE", `/api/admin/users/${uid}`);
          toast(`已永久删除用户「${name}」`);
          await loadUsers();
        }
      } catch (err) {
        toast(err.message, "err");
      }
    });

    // 用户抽屉关闭 & 内联评论处置
    $("#closeDrawerBtn").addEventListener("click", () => $("#userDrawerBackdrop").classList.add("hidden"));
    $("#userDrawerBackdrop").addEventListener("click", (e) => {
      if (e.target === $("#userDrawerBackdrop")) $("#userDrawerBackdrop").classList.add("hidden");
    });
    $("#drawerBody").addEventListener("click", async (e) => {
      const btn = e.target.closest("[data-drawer-act]");
      if (!btn) return;
      const act = btn.dataset.drawerAct;
      const cid = Number(btn.dataset.cid);
      const uid = Number(btn.dataset.uid);
      try {
        if (act === "hide-c") {
          const reason = prompt("请输入屏蔽该评论的原因：", "违反社区评论规范") ?? "";
          await api("POST", `/api/admin/comments/${cid}/status`, { status: "hidden", reason });
          toast(`已屏蔽评论 #${cid}`);
        } else if (act === "restore-c") {
          await api("POST", `/api/admin/comments/${cid}/status`, { status: "normal", reason: "" });
          toast(`已恢复评论 #${cid}`);
        } else if (act === "del-c") {
          if (!confirm(`确定彻底删除评论 #${cid} 吗？`)) return;
          await api("DELETE", `/api/admin/comments/${cid}`);
          toast(`已删除评论 #${cid}`);
        }
        await openUserDrawer(uid);
      } catch (err) {
        toast(err.message, "err");
      }
    });

    // 封禁弹窗
    const closeBan = () => $("#banModalBackdrop").classList.add("hidden");
    $("#closeBanModalBtn").addEventListener("click", closeBan);
    $("#cancelBanModalBtn").addEventListener("click", closeBan);
    $("#banModalForm").addEventListener("submit", async (e) => {
      e.preventDefault();
      const uid = Number($("#banTargetUid").value);
      const status = $("#banStatusSelect").value;
      const durationHours = Number($("#banDurationSelect").value || 0);
      const reason = $("#banReasonInput").value.trim();
      try {
        await api("POST", `/api/admin/users/${uid}/ban`, { status, reason, durationHours });
        closeBan();
        toast(`已更新用户 #${uid} 处罚状态为：${status}`);
        await loadCurrentView();
      } catch (err) {
        toast(err.message, "err");
      }
    });

    // 评论筛选、扫描与行操作
    $("#commentFilterBtn").addEventListener("click", loadComments);
    $("#commentSearchInput").addEventListener("keydown", (e) => e.key === "Enter" && loadComments());
    $("#scanPreviewBtn").addEventListener("click", () => runCommentScan("preview"));
    $("#scanHideBtn").addEventListener("click", () => runCommentScan("hide"));
    $("#scanMaskBtn").addEventListener("click", () => runCommentScan("mask"));
    $("#commentsTbody").addEventListener("click", async (e) => {
      const btn = e.target.closest("[data-cact]");
      if (!btn) return;
      const act = btn.dataset.cact;
      try {
        if (act === "hide") {
          const cid = Number(btn.dataset.cid);
          const reason = prompt("请输入封禁/屏蔽该评论的原因：", "违反社区评论规范");
          if (reason === null) return;
          await api("POST", `/api/admin/comments/${cid}/status`, { status: "hidden", reason });
          toast(`评论 #${cid} 已封禁屏蔽`);
          await loadComments();
        } else if (act === "restore") {
          const cid = Number(btn.dataset.cid);
          await api("POST", `/api/admin/comments/${cid}/status`, { status: "normal", reason: "" });
          toast(`评论 #${cid} 已恢复正常展示`);
          await loadComments();
        } else if (act === "delete") {
          const cid = Number(btn.dataset.cid);
          if (!confirm(`确定永久删除评论 #${cid}（连同其楼中楼回复）吗？`)) return;
          await api("DELETE", `/api/admin/comments/${cid}`);
          toast(`评论 #${cid} 已彻底删除`);
          await loadComments();
        } else if (act === "ban-author") {
          openBanModal(Number(btn.dataset.uid), btn.dataset.name);
        }
      } catch (err) {
        toast(err.message, "err");
      }
    });

    // 违禁词增删改与测试
    $("#addWordForm").addEventListener("submit", async (e) => {
      e.preventDefault();
      const raw = $("#newWordInput").value.trim();
      if (!raw) return;
      const mode = $("#newWordMode").value;
      const category = $("#newWordCategory").value;
      try {
        const res = await api("POST", "/api/admin/banned-words", { word: raw, mode, category });
        $("#newWordInput").value = "";
        toast(`已保存 ${res.items?.length || 0} 个违禁词`);
        await loadBannedWords();
      } catch (err) {
        toast(err.message, "err");
      }
    });
    $("#runTestModBtn").addEventListener("click", async () => {
      const text = $("#testModInput").value;
      try {
        const res = await api("POST", "/api/admin/banned-words/test", { text });
        const box = $("#testModResult");
        if (res.blocked) {
          box.innerHTML = `<strong style="color:#b91c1c;">🚫 触发拦截禁止发布</strong> · 命中：${esc(res.blockedWords.join("、"))}`;
        } else if (res.filtered) {
          box.innerHTML = `<strong style="color:#0369a1;">✨ 自动打码放行</strong> · 预览：${esc(res.filteredText)}`;
        } else {
          box.innerHTML = `<strong style="color:#047857;">✅ 检测通过</strong> · 未命中任何违禁词`;
        }
      } catch (err) {
        toast(err.message, "err");
      }
    });
    $("#wordsTbody").addEventListener("click", async (e) => {
      const el = e.target.closest("[data-wact]");
      if (!el) return;
      const act = el.dataset.wact;
      const wid = Number(el.dataset.wid);
      try {
        if (act === "toggle-mode") {
          const nextMode = el.dataset.mode === "block" ? "mask" : "block";
          await api("POST", `/api/admin/banned-words/${wid}`, { mode: nextMode });
          toast(`已切换策略为：${nextMode === "block" ? "禁止发布" : "自动打码 ***"}`);
          await loadBannedWords();
        } else if (act === "delete") {
          if (!confirm(`确定移除违禁词「${el.dataset.word}」吗？`)) return;
          await api("DELETE", `/api/admin/banned-words/${wid}`);
          toast(`已移除违禁词「${el.dataset.word}」`);
          await loadBannedWords();
        }
      } catch (err) {
        toast(err.message, "err");
      }
    });

    // 游记管理 & 日志筛选
    $("#diaryFilterBtn").addEventListener("click", loadDiaries);
    $("#diarySearchInput").addEventListener("keydown", (e) => e.key === "Enter" && loadDiaries());
    $("#diariesTbody").addEventListener("click", async (e) => {
      const btn = e.target.closest("[data-dact='delete']");
      if (!btn) return;
      const did = Number(btn.dataset.did);
      if (!confirm(`确定删除游记《${btn.dataset.title}》(#${did}) 及其全部评论吗？`)) return;
      try {
        await api("DELETE", `/api/admin/diaries/${did}`);
        toast(`已删除游记 #${did}`);
        await loadDiaries();
      } catch (err) {
        toast(err.message, "err");
      }
    });
    $("#logFilterBtn").addEventListener("click", loadLogs);
  }

  // ---------- 实时同步心跳（其他端注册/评论/处置时自动刷新） ----------
  let lastRevs = { usersRev: 0, diariesRev: 0, commentsRev: 0, bannedWordsRev: 0 };
  async function pollAdminSync() {
    if (!state.token || $("#appView").classList.contains("hidden")) return;
    try {
      const v = await api("GET", "/api/sync/version");
      const first = lastRevs.commentsRev === 0;
      const changed =
        v.usersRev !== lastRevs.usersRev ||
        v.diariesRev !== lastRevs.diariesRev ||
        v.commentsRev !== lastRevs.commentsRev ||
        v.bannedWordsRev !== lastRevs.bannedWordsRev;
      lastRevs = v;
      if (!first && changed) {
        await loadCurrentView();
      }
    } catch {
      // 忽略单次心跳超时
    }
  }

  // ---------- 启动校验 ----------
  async function boot() {
    bindEvents();
    setInterval(pollAdminSync, 3000);
    if (!state.token) {
      showLogin();
      return;
    }
    try {
      // 验证已有 Token 是否仍具管理员权限并拉取当前管理员精确身份
      const meResp = await api("GET", "/api/admin/me");
      state.me = meResp.user || { name: "admin", uid: 0 };
      showApp();
      await switchView("dashboard");
      pollAdminSync();
    } catch {
      signOut();
    }
  }

  boot();
})();
