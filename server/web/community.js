// server/web/community.js — 智游旅友互通社区平台（实时同步评论/游记/关注/私信）
(() => {
  const TOKEN_KEY = "ts_community_token_v1";
  const USER_KEY = "ts_community_user_v1";

  const state = {
    token: localStorage.getItem(TOKEN_KEY) || "",
    me: JSON.parse(localStorage.getItem(USER_KEY) || "null"),
    activeTab: "diaries",
    diaries: [],
    selectedDiaryId: null,
    replyParentId: 0,
    replyAuthor: "",
    travelers: [],
    conversations: [],
    activePeerUid: null,
    activePeerName: "",
    authMode: "login",
    revs: { usersRev: 0, diariesRev: 0, commentsRev: 0, messagesRev: 0 },
  };

  const $ = (s) => document.querySelector(s);
  const $$ = (s) => Array.from(document.querySelectorAll(s));
  const esc = (v) => String(v ?? "").replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;").replace(/"/g, "&quot;");

  function fmtTime(ts) {
    if (!ts) return "";
    const d = new Date(Number(ts) * 1000);
    const p = (n) => String(n).padStart(2, "0");
    return `${d.getMonth() + 1}-${p(d.getDate())} ${p(d.getHours())}:${p(d.getMinutes())}`;
  }

  function apiBase() {
    const o = window.location.origin;
    return (!o || o === "null" || window.location.protocol === "file:") ? "http://127.0.0.1:8710" : o;
  }

  function toast(msg, kind = "ok") {
    const el = document.createElement("div");
    el.className = `toast ${kind}`;
    el.textContent = msg;
    $("#toastStack").appendChild(el);
    setTimeout(() => el.remove(), 3000);
  }

  async function api(method, path, body = null) {
    const headers = {};
    if (state.token) headers["Authorization"] = `Bearer ${state.token}`;
    if (body !== null) headers["Content-Type"] = "application/json";
    let res;
    try {
      res = await fetch(`${apiBase()}${path}`, {
        method, headers,
        body: body !== null ? JSON.stringify(body) : undefined,
      });
    } catch (_) {
      throw new Error(`无法连接平台后端（${apiBase()}）`);
    }
    const data = await res.json().catch(() => ({}));
    if (!res.ok) {
      if (res.status === 401 && path !== "/api/login" && path !== "/api/register") {
        logout(false);
      }
      throw new Error(data.error || `请求失败 (HTTP ${res.status})`);
    }
    return data;
  }

  function renderUserArea() {
    const box = $("#userArea");
    if (state.me) {
      box.innerHTML = `
        <span class="user-chip">👤 ${esc(state.me.name)}${state.me.role === "admin" ? " (管理员)" : ""}</span>
        <button id="logoutBtn" class="btn btn-ghost btn-sm">退出</button>`;
      $("#logoutBtn").onclick = () => logout(true);
    } else {
      box.innerHTML = `<button id="openAuthBtn" class="btn btn-primary btn-sm">登录 / 注册</button>`;
      $("#openAuthBtn").onclick = () => openAuthModal("login");
    }
  }

  function logout(notify = true) {
    state.token = "";
    state.me = null;
    localStorage.removeItem(TOKEN_KEY);
    localStorage.removeItem(USER_KEY);
    renderUserArea();
    if (notify) toast("已退出登录");
    loadDiaries();
    loadTravelers();
  }

  function openAuthModal(mode = "login") {
    state.authMode = mode;
    $("#swLogin").classList.toggle("active", mode === "login");
    $("#swRegister").classList.toggle("active", mode === "register");
    $("#authModalTitle").textContent = mode === "login" ? "登录智游互通平台" : "注册新账号（全平台互通）";
    $("#authSubmitBtn").textContent = mode === "login" ? "登录" : "注册并登录";
    $("#authError").classList.add("hidden");
    $("#authModal").classList.remove("hidden");
    $("#authUser").focus();
  }

  async function submitAuth(ev) {
    ev.preventDefault();
    const name = $("#authUser").value.trim();
    const password = $("#authPass").value;
    const errEl = $("#authError");
    errEl.classList.add("hidden");
    try {
      const path = state.authMode === "login" ? "/api/login" : "/api/register";
      const resp = await api("POST", path, { name, password });
      state.token = resp.token;
      state.me = resp.user;
      localStorage.setItem(TOKEN_KEY, state.token);
      localStorage.setItem(USER_KEY, JSON.stringify(state.me));
      $("#authPass").value = "";
      $("#authModal").classList.add("hidden");
      renderUserArea();
      toast(`欢迎，${state.me.name}！`);
      await Promise.all([loadDiaries(), loadTravelers(), loadConversations()]);
    } catch (err) {
      errEl.textContent = err.message;
      errEl.classList.remove("hidden");
    }
  }

  // ---------- 1. 游记与实时评论 ----------
  async function loadDiaries(silent = false) {
    try {
      const data = await api("GET", "/api/diaries");
      state.diaries = data.diaries || [];
      renderDiaryList();
      if (state.selectedDiaryId) {
        const found = state.diaries.find((d) => d.id === state.selectedDiaryId);
        if (found) renderDiaryDetail(found);
        else if (state.diaries.length) selectDiary(state.diaries[0].id);
      } else if (state.diaries.length) {
        selectDiary(state.diaries[0].id);
      }
    } catch (err) {
      if (!silent) toast(err.message, "err");
    }
  }

  const AVATAR_GRADIENTS = [
    "linear-gradient(135deg,#2563eb,#06b6d4)",
    "linear-gradient(135deg,#7c3aed,#ec4899)",
    "linear-gradient(135deg,#059669,#10b981)",
    "linear-gradient(135deg,#d97706,#f59e0b)",
    "linear-gradient(135deg,#e11d48,#f97316)",
    "linear-gradient(135deg,#0284c7,#38bdf8)",
    "linear-gradient(135deg,#4f46e5,#818cf8)",
    "linear-gradient(135deg,#0d9488,#2dd4bf)",
  ];

  function avatarHtml(name, uid, size = 22) {
    const clean = String(name || "").trim();
    const initial = clean ? clean[0].toUpperCase() : "游";
    let h = 2166136261;
    for (let i = 0; i < clean.length; i++) {
      h ^= clean.charCodeAt(i);
      h = Math.imul(h, 16777619) >>> 0;
    }
    const bg = AVATAR_GRADIENTS[h % AVATAR_GRADIENTS.length];
    const fs = Math.max(10, Math.round(size * 0.48));
    const imgTag = uid > 0
      ? `<img src="${apiBase()}/api/users/${uid}/avatar" alt="" onerror="this.remove()" />`
      : "";
    return `<span class="user-avatar" style="width:${size}px;height:${size}px;font-size:${fs}px;background:${bg};">${esc(initial)}${imgTag}</span>`;
  }

  const EMOJI_GROUPS = [
    { label: "常用表情", items: ["😀","😄","😁","😂","🤣","😊","😍","🥰","😎","🥳","🤩","🤔","😅","🥹","😭","😱","😤","😴","🤗","🤭","😉","😋","🫠","🫡"] },
    { label: "互动点赞", items: ["👍","👎","👏","🙌","🤝","🙏","❤️","🔥","✨","🎉","🌟","💯","💪","👌","✌️","🫶"] },
    { label: "旅行打卡", items: ["✈️","🚄","🏔️","🏖️","🌅","🏯","🌸","🍁","⛄","📸","🍜","🧭","⛺","🎡","🌊","🧳"] },
  ];

  let activeEmojiPopup = null;
  function closeEmojiPopup() {
    if (activeEmojiPopup) {
      activeEmojiPopup.remove();
      activeEmojiPopup = null;
    }
  }
  document.addEventListener("click", (ev) => {
    if (activeEmojiPopup && !activeEmojiPopup.contains(ev.target) && !ev.target.closest(".emoji-trigger-btn")) {
      closeEmojiPopup();
    }
  });

  function openEmojiPicker(anchorBtn, inputEl) {
    if (!anchorBtn || !inputEl || inputEl.disabled) return;
    if (activeEmojiPopup && activeEmojiPopup._anchor === anchorBtn) {
      closeEmojiPopup();
      return;
    }
    closeEmojiPopup();

    const pop = document.createElement("div");
    pop.className = "emoji-popover";
    pop._anchor = anchorBtn;
    let tabIdx = 0;

    const renderPop = () => {
      const tabs = EMOJI_GROUPS.map((g, i) =>
        `<button type="button" class="emoji-tab ${i === tabIdx ? "active" : ""}" data-tab="${i}">${g.label}</button>`
      ).join("");
      const cells = EMOJI_GROUPS[tabIdx].items.map((em) =>
        `<button type="button" class="emoji-cell" data-em="${em}">${em}</button>`
      ).join("");
      pop.innerHTML = `<div class="emoji-tabs">${tabs}</div><div class="emoji-grid">${cells}</div>`;
      pop.querySelectorAll(".emoji-tab").forEach((b) => {
        b.onclick = (e) => { e.stopPropagation(); tabIdx = Number(b.dataset.tab); renderPop(); };
      });
      pop.querySelectorAll(".emoji-cell").forEach((b) => {
        b.onclick = (e) => {
          e.stopPropagation();
          const em = b.dataset.em;
          const start = inputEl.selectionStart ?? inputEl.value.length;
          const end = inputEl.selectionEnd ?? inputEl.value.length;
          inputEl.value = inputEl.value.slice(0, start) + em + inputEl.value.slice(end);
          inputEl.focus();
          const nextPos = start + em.length;
          try { inputEl.setSelectionRange(nextPos, nextPos); } catch {}
          closeEmojiPopup();
        };
      });
    };
    renderPop();
    document.body.appendChild(pop);

    const rect = anchorBtn.getBoundingClientRect();
    const popRect = pop.getBoundingClientRect();
    let top = rect.top - popRect.height - 8;
    if (top < 10) top = rect.bottom + 8;
    let left = rect.left;
    if (left + popRect.width > window.innerWidth - 10) left = window.innerWidth - popRect.width - 10;
    if (left < 10) left = 10;
    pop.style.top = `${top}px`;
    pop.style.left = `${left}px`;
    activeEmojiPopup = pop;
  }

  function formatIpBadge(ipLoc) {
    const s = String(ipLoc || "").trim();
    return `IP属地：${s || "未知"}`;
  }

  function renderDiaryList() {
    const q = ($("#diarySearchInput").value || "").trim().toLowerCase();
    const list = state.diaries.filter((d) => !q || `${d.title} ${d.destination} ${d.authorName}`.toLowerCase().includes(q));
    const el = $("#diaryFeed");
    if (!list.length) {
      el.innerHTML = `<div class="empty-mini">暂无匹配游记</div>`;
      return;
    }
    el.innerHTML = list.map((d) => {
      const avg = d.ratingCount > 0 ? (d.ratingSum / d.ratingCount).toFixed(1) : "—";
      return `
        <div class="diary-item ${d.id === state.selectedDiaryId ? "selected" : ""}" data-id="${d.id}">
          <div class="diary-item-top">
            <span class="dest-pill">📍 ${esc(d.destination)}</span>
            <span>★ ${avg} · 💬 ${(d.comments || []).length}</span>
          </div>
          <h4>${esc(d.title)}</h4>
          <p class="author-inline">${avatarHtml(d.authorName, d.authorUid || 0, 20)}<span>${esc(d.authorName)}</span><span class="ip-tag">${esc(formatIpBadge(d.ipLocation))}</span><span>· 🔥 ${d.views}</span></p>
        </div>`;
    }).join("");
    el.querySelectorAll(".diary-item").forEach((node) => {
      node.onclick = () => selectDiary(Number(node.dataset.id));
    });
  }

  function selectDiary(id) {
    state.selectedDiaryId = id;
    state.replyParentId = 0;
    state.replyAuthor = "";
    renderDiaryList();
    const d = state.diaries.find((x) => x.id === id);
    if (d) renderDiaryDetail(d);
  }

  function renderDiaryDetail(d) {
    const avg = d.ratingCount > 0 ? (d.ratingSum / d.ratingCount).toFixed(2) : "0.00";
    const comments = d.comments || [];
    const roots = comments.filter((c) => !c.parentId);
    const repliesMap = new Map();
    comments.filter((c) => c.parentId).forEach((r) => {
      if (!repliesMap.has(r.parentId)) repliesMap.set(r.parentId, []);
      repliesMap.get(r.parentId).push(r);
    });

    const renderCard = (c, isReply) => {
      const av = avatarHtml(c.author, c.authorUid || 0, isReply ? 20 : 24);
      const ipText = esc(formatIpBadge(c.ipLocation));
      if (c.hidden || c.status === "hidden") {
        return `<div class="comment-card ${isReply ? "reply" : ""} hidden-comment">
          <div class="comment-top"><span class="author-inline">${av}<span>${esc(c.author)}</span><span>· ${esc(c.date)}</span><span class="ip-tag">${ipText}</span></span><span>管理员已屏蔽</span></div>
          <div>🚫 该评论因违规已被管理员屏蔽</div>
        </div>`;
      }
      return `<div class="comment-card ${isReply ? "reply" : ""}">
        <div class="comment-top">
          <span class="author-inline">${av}<span class="comment-author">${esc(c.author)}</span>${isReply ? "<span>回复</span>" : `<span>· ★ ${Number(c.rating || 0).toFixed(1)}</span>`}</span>
          <span>${esc(c.date)} · <span class="ip-tag">${ipText}</span></span>
        </div>
        <div class="comment-body">${esc(c.content)}</div>
        <div class="comment-actions">
          <button class="pill-act ${c.myReaction === 1 ? "liked" : ""}" data-react="like" data-cid="${c.id}">👍 ${c.likes || 0}</button>
          <button class="pill-act ${c.myReaction === -1 ? "disliked" : ""}" data-react="dislike" data-cid="${c.id}">👎 ${c.dislikes || 0}</button>
          <button class="pill-act" data-reply="${isReply ? c.parentId : c.id}" data-author="${esc(c.author)}">回复</button>
        </div>
      </div>`;
    };

    const threadHtml = roots.length
      ? roots.map((r) => renderCard(r, false) + (repliesMap.get(r.id) || []).map((sub) => renderCard(sub, true)).join("")).join("")
      : `<div class="empty-mini">暂无评论，来抢第一个沙发吧！</div>`;

    const col = $("#diaryDetailCol");
    col.innerHTML = `
      <div class="detail-hero">
        <div class="detail-meta">
          <span class="author-inline">${avatarHtml(d.authorName, d.authorUid || 0, 24)}<strong>${esc(d.authorName)}</strong></span>
          <span>📍 ${esc(d.destination)}</span>
          <span class="ip-pill-hero">${esc(formatIpBadge(d.ipLocation))}</span>
        </div>
        <h2>${esc(d.title)}</h2>
        <div class="detail-meta"><span>🔥 热度 ${d.views}</span><span>⭐ 均分 ${avg}（${d.ratingCount} 人评）</span><span>💬 ${comments.length} 条评论</span></div>
      </div>
      <div class="detail-body">${esc(d.content)}</div>
      <div class="comments-head">
        <h3>💬 实时评论区（管理员删评/屏蔽后自动实时同步）</h3>
      </div>
      <div id="commentThreadBox">${threadHtml}</div>
      <div class="comment-compose">
        <div id="replyBanner" class="reply-banner ${state.replyParentId ? "" : "hidden"}">
          <span>正在回复 @${esc(state.replyAuthor)}</span>
          <button type="button" id="cancelReplyBtn" class="btn btn-ghost btn-xs">取消回复</button>
        </div>
        <form id="commentForm" class="compose-row">
          <select id="commentScore">
            <option value="5">★ 5.0</option>
            <option value="4.5">★ 4.5</option>
            <option value="4">★ 4.0</option>
            <option value="3">★ 3.0</option>
            <option value="2">★ 2.0</option>
            <option value="1">★ 1.0</option>
          </select>
          <button type="button" id="commentEmojiBtn" class="emoji-trigger-btn" title="插入常用表情">😊</button>
          <input id="commentText" type="text" placeholder="写下真实评价或避坑建议（支持表情，实时同步至桌面端）..." required />
          <button type="submit" class="btn btn-primary">发表评论</button>
        </form>
      </div>`;

    col.querySelectorAll("[data-react]").forEach((btn) => {
      btn.onclick = async () => {
        if (!state.me) { openAuthModal("login"); return; }
        try {
          await api("POST", `/api/diaries/${d.id}/comments/${btn.dataset.cid}/react`, { kind: btn.dataset.react });
          await loadDiaries(true);
        } catch (err) { toast(err.message, "err"); }
      };
    });
    col.querySelectorAll("[data-reply]").forEach((btn) => {
      btn.onclick = () => {
        state.replyParentId = Number(btn.dataset.reply);
        state.replyAuthor = btn.dataset.author;
        renderDiaryDetail(d);
        $("#commentText").focus();
      };
    });
    const cancelBtn = $("#cancelReplyBtn");
    if (cancelBtn) cancelBtn.onclick = () => { state.replyParentId = 0; state.replyAuthor = ""; renderDiaryDetail(d); };
    const commentEmojiBtn = $("#commentEmojiBtn");
    if (commentEmojiBtn) {
      commentEmojiBtn.onclick = (e) => { e.stopPropagation(); openEmojiPicker(commentEmojiBtn, $("#commentText")); };
    }
    $("#commentForm").onsubmit = async (ev) => {
      ev.preventDefault();
      if (!state.me) { openAuthModal("login"); return; }
      const content = $("#commentText").value.trim();
      if (!content) return;
      try {
        const res = await api("POST", `/api/diaries/${d.id}/comments`, {
          author: state.me.name,
          rating: state.replyParentId ? 0 : Number($("#commentScore").value),
          parentId: state.replyParentId,
          content,
          source: "Web 互通社区",
        });
        state.replyParentId = 0;
        state.replyAuthor = "";
        toast(res.filtered ? "评论已发布（部分敏感词已自动打码为 ***）" : "评论发布成功！");
        await loadDiaries(true);
      } catch (err) {
        toast(err.message, "err");
      }
    };
  }

  // ---------- 2. 旅友广场 ----------
  async function loadTravelers(silent = false) {
    try {
      const q = encodeURIComponent(($("#travelerSearchInput").value || "").trim());
      const data = await api("GET", `/api/community/users?q=${q}`);
      state.travelers = data.users || [];
      renderTravelers();
    } catch (err) {
      if (!silent) toast(err.message, "err");
    }
  }

  function renderTravelers() {
    const grid = $("#travelerGrid");
    if (!state.travelers.length) {
      grid.innerHTML = `<div class="empty-state">暂无匹配旅友</div>`;
      return;
    }
    grid.innerHTML = state.travelers.map((u) => {
      const tags = (u.interests || []).length
        ? u.interests.map((t) => `<span class="tag-chip">#${esc(t)}</span>`).join("")
        : `<span class="sub">暂未填写兴趣标签</span>`;
      const actionHtml = u.isMe
        ? `<button class="btn btn-ghost btn-sm full" data-profile="${u.uid}">查看我的主页</button>`
        : `<button class="btn ${u.isFollowing ? "btn-ghost" : "btn-primary"} btn-sm" data-follow="${u.uid}" data-on="${u.isFollowing ? "0" : "1"}">${u.isFollowing ? "✓ 已关注" : "+ 关注"}</button>
           <button class="btn btn-outline btn-sm" data-dm="${u.uid}" data-name="${esc(u.name)}">💬 私信</button>
           <button class="btn btn-ghost btn-sm" data-profile="${u.uid}">主页</button>`;
      return `<div class="traveler-card">
        <div class="traveler-top">
          <div class="avatar ${u.role === "admin" ? "admin" : ""}">${esc(u.name.slice(0, 1).toUpperCase())}</div>
          <div>
            <div class="traveler-name">${esc(u.name)}
              ${u.role === "admin" ? `<span class="role-tag">管理员</span>` : ""}
              ${u.status === "muted" ? `<span class="mute-tag">禁言中</span>` : ""}
            </div>
            <div class="sub">UID #${u.uid}</div>
          </div>
        </div>
        <div class="tag-list">${tags}</div>
        <div class="traveler-stats">
          <span>👥 粉丝 ${u.followerCount}</span>
          <span>📝 游记 ${u.diaryCount}</span>
          <span>💬 评论 ${u.commentCount}</span>
          <span>❤ 收藏 ${u.favoriteCount}</span>
        </div>
        <div class="traveler-acts">${actionHtml}</div>
      </div>`;
    }).join("");

    grid.querySelectorAll("[data-follow]").forEach((btn) => {
      btn.onclick = async () => {
        if (!state.me) { openAuthModal("login"); return; }
        try {
          await api("POST", `/api/users/${btn.dataset.follow}/follow`, { follow: btn.dataset.on === "1" });
          await loadTravelers(true);
        } catch (err) { toast(err.message, "err"); }
      };
    });
    grid.querySelectorAll("[data-dm]").forEach((btn) => {
      btn.onclick = () => {
        if (!state.me) { openAuthModal("login"); return; }
        openDmWith(Number(btn.dataset.dm), btn.dataset.name);
      };
    });
    grid.querySelectorAll("[data-profile]").forEach((btn) => {
      btn.onclick = () => openProfileModal(Number(btn.dataset.profile));
    });
  }

  async function openProfileModal(uid) {
    try {
      const data = await api("GET", `/api/community/users/${uid}`);
      const u = data.user;
      $("#profileModalTitle").textContent = `${u.name}（UID #${u.uid}）的公开主页`;
      const diariesHtml = (u.diaries || []).length
        ? u.diaries.map((d) => `<div class="comment-card"><strong>${esc(d.title)}</strong> <span class="sub">📍 ${esc(d.destination)} · 🔥 ${d.views} · ★ ${d.avgRating}</span></div>`).join("")
        : `<div class="empty-mini">暂未发布游记</div>`;
      const commHtml = (u.comments || []).length
        ? u.comments.map((c) => `<div class="comment-card ${c.hidden ? "hidden-comment" : ""}"><div class="sub">评《${esc(c.diaryTitle)}》 · ${esc(c.date)}</div><div>${esc(c.content)}</div></div>`).join("")
        : `<div class="empty-mini">暂无公开评论</div>`;
      $("#profileModalBody").innerHTML = `
        <p class="sub">角色：${u.role === "admin" ? "管理员" : "普通用户"} · 粉丝 ${u.followerCount} · 关注 ${u.followingCount}</p>
        <div class="tag-list" style="margin:8px 0 14px;">${(u.interests || []).map((t) => `<span class="tag-chip">#${esc(t)}</span>`).join("") || "<span class='sub'>未设置标签</span>"}</div>
        <h4>📝 发布的游记（${(u.diaries || []).length}）</h4>${diariesHtml}
        <h4>💬 发布的评论（${(u.comments || []).length}）</h4>${commHtml}`;
      $("#profileModal").classList.remove("hidden");
    } catch (err) {
      toast(err.message, "err");
    }
  }

  // ---------- 3. 私信 ----------
  async function loadConversations(silent = false) {
    if (!state.me) {
      $("#convList").innerHTML = `<div class="empty-mini">登录后可与旅友实时私信</div>`;
      $("#unreadBadge").classList.add("hidden");
      return;
    }
    try {
      const data = await api("GET", "/api/messages/conversations");
      state.conversations = data.conversations || [];
      const totalUnread = state.conversations.reduce((s, c) => s + (c.unreadCount || 0), 0);
      const badge = $("#unreadBadge");
      badge.textContent = String(totalUnread);
      badge.classList.toggle("hidden", totalUnread <= 0);
      renderConversations();
      if (state.activePeerUid) await loadMessages(state.activePeerUid, true);
    } catch (err) {
      if (!silent) toast(err.message, "err");
    }
  }

  function renderConversations() {
    const el = $("#convList");
    if (!state.conversations.length && !state.activePeerUid) {
      el.innerHTML = `<div class="empty-mini">暂无私信记录，去「旅友广场」找位旅友打招呼吧</div>`;
      return;
    }
    el.innerHTML = state.conversations.map((c) => `
      <div class="conv-item ${c.peerUid === state.activePeerUid ? "active" : ""}" data-peer="${c.peerUid}" data-name="${esc(c.peerName)}">
        <div class="conv-top">
          <span>${esc(c.peerName)}${c.unreadCount ? ` <span class="badge">${c.unreadCount}</span>` : ""}</span>
          <span class="sub">${fmtTime(c.lastTime)}</span>
        </div>
        <div class="conv-preview">${esc(c.lastMessage)}</div>
      </div>`).join("");
    el.querySelectorAll(".conv-item").forEach((n) => {
      n.onclick = () => openDmWith(Number(n.dataset.peer), n.dataset.name);
    });
  }

  async function openDmWith(peerUid, peerName) {
    switchTab("messages");
    state.activePeerUid = peerUid;
    state.activePeerName = peerName;
    $("#dmChatHead").textContent = `💬 正在与 ${peerName}（UID #${peerUid}）实时交流`;
    $("#dmInput").disabled = false;
    $("#dmSendBtn").disabled = false;
    const dmEmojiBtn = $("#dmEmojiBtn");
    if (dmEmojiBtn) dmEmojiBtn.disabled = false;
    await loadMessages(peerUid, false);
    await loadConversations(true);
  }

  async function loadMessages(peerUid, silent = false) {
    if (!state.me || !peerUid) return;
    try {
      const data = await api("GET", `/api/messages?peerUid=${peerUid}`);
      const msgs = data.messages || [];
      const box = $("#dmMessages");
      box.innerHTML = msgs.length
        ? msgs.map((m) => `
          <div class="bubble-row ${m.isMine ? "mine" : "theirs"}">
            <div class="bubble">${esc(m.content)}</div>
            <div class="bubble-time">${esc(m.senderName)} · ${fmtTime(m.createdAt)}</div>
          </div>`).join("")
        : `<div class="empty-state">还没有消息，发一句打个招呼吧！</div>`;
      box.scrollTop = box.scrollHeight;
    } catch (err) {
      if (!silent) toast(err.message, "err");
    }
  }

  // ---------- 4. 发布游记 ----------
  async function handlePublish(ev) {
    ev.preventDefault();
    if (!state.me) { openAuthModal("login"); return; }
    const title = $("#pubTitle").value.trim();
    const destination = $("#pubDest").value.trim();
    const content = $("#pubContent").value.trim();
    const tags = ($("#pubTags").value || "").split(/[,，\s]+/).map((s) => s.trim()).filter(Boolean);
    try {
      const res = await api("POST", "/api/diaries", {
        title, destination, content, tags,
        authorId: state.me.name, authorName: state.me.name,
        sourceInfo: "Web 互通社区原创", views: 1,
      });
      $("#publishForm").reset();
      toast(res.filtered ? "游记已发布（部分敏感词已自动打码）" : "游记已发布并同步至全平台！");
      switchTab("diaries");
      await loadDiaries(true);
      if (res.id) selectDiary(res.id);
    } catch (err) {
      toast(err.message, "err");
    }
  }

  // ---------- 实时同步心跳（2.5s 轻量版本号监听） ----------
  async function pollSyncVersion() {
    try {
      const v = await api("GET", "/api/sync/version");
      const prev = state.revs;
      const firstRun = prev.commentsRev === 0;
      state.revs = v;
      if (firstRun) return;

      if (v.commentsRev !== prev.commentsRev || v.diariesRev !== prev.diariesRev) {
        await loadDiaries(true);
        if (state.activeTab === "diaries") {
          $("#liveSyncPill").textContent = "● 评论/游记已实时刷新";
          setTimeout(() => { $("#liveSyncPill").textContent = "● 实时同步"; }, 1800);
        }
      }
      if (v.usersRev !== prev.usersRev) {
        await loadTravelers(true);
      }
      if (v.messagesRev !== prev.messagesRev && state.me) {
        await loadConversations(true);
      }
    } catch (_) {
      $("#liveSyncPill").textContent = "○ 重连中...";
    }
  }

  function switchTab(tab) {
    state.activeTab = tab;
    $$(".tab-btn").forEach((b) => b.classList.toggle("active", b.dataset.tab === tab));
    $$(".tab-pane").forEach((p) => p.classList.toggle("active", p.id === `tab-${tab}`));
    if (tab === "travelers") loadTravelers(true);
    if (tab === "messages") loadConversations(true);
  }

  async function init() {
    renderUserArea();
    $$(".tab-btn").forEach((b) => { b.onclick = () => switchTab(b.dataset.tab); });
    $("#diarySearchInput").oninput = renderDiaryList;
    $("#diaryRefreshBtn").onclick = () => loadDiaries(false);
    $("#travelerSearchBtn").onclick = () => loadTravelers(false);
    $("#travelerSearchInput").onkeydown = (e) => { if (e.key === "Enter") loadTravelers(false); };
    $("#dmRefreshBtn").onclick = () => loadConversations(false);
    const dmEmojiBtn = $("#dmEmojiBtn");
    if (dmEmojiBtn) {
      dmEmojiBtn.onclick = (e) => { e.stopPropagation(); openEmojiPicker(dmEmojiBtn, $("#dmInput")); };
    }
    $("#dmSendForm").onsubmit = async (ev) => {
      ev.preventDefault();
      if (!state.me || !state.activePeerUid) return;
      const content = $("#dmInput").value.trim();
      if (!content) return;
      try {
        await api("POST", "/api/messages", { toUid: state.activePeerUid, content });
        $("#dmInput").value = "";
        await loadMessages(state.activePeerUid, true);
        await loadConversations(true);
      } catch (err) { toast(err.message, "err"); }
    };
    $("#publishForm").onsubmit = handlePublish;
    $("#closeAuthModal").onclick = () => $("#authModal").classList.add("hidden");
    $("#closeProfileModal").onclick = () => $("#profileModal").classList.add("hidden");
    $("#swLogin").onclick = () => openAuthModal("login");
    $("#swRegister").onclick = () => openAuthModal("register");
    $("#authForm").onsubmit = submitAuth;

    try {
      const info = await api("GET", "/api/server-info");
      if (info.lanUrls && info.lanUrls.length) {
        $("#lanInfoText").textContent = `局域网多机互通地址：${info.lanUrls[0]}/community`;
      }
    } catch (_) {}

    await Promise.all([loadDiaries(true), loadTravelers(true), loadConversations(true), pollSyncVersion()]);
    setInterval(pollSyncVersion, 2500);
  }

  document.addEventListener("DOMContentLoaded", init);
})();
