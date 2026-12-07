(() => {
  // 1. 拉取服务器实时统计（/api/health）
  const liveVal = document.getElementById("liveStatsValue");
  const liveSub = document.getElementById("liveStatsSub");
  const statusText = document.getElementById("serverStatusText");
  const dot = document.getElementById("serverDot");

  fetch("/api/health")
    .then((res) => (res.ok ? res.json() : Promise.reject(new Error("HTTP " + res.status))))
    .then((data) => {
      if (data && data.stats) {
        const { users = 0, diaries = 0, comments = 0 } = data.stats;
        if (liveVal) liveVal.textContent = `${users} / ${diaries}`;
        if (liveSub) liveSub.textContent = `已累计 ${comments} 条真实游客点评 · 实时同步`;
        if (statusText) statusText.textContent = `云端服务运行中 · ${users} 位用户 · ${diaries} 篇游记`;
      }
    })
    .catch(() => {
      if (dot) dot.style.background = "#f59e0b";
      if (liveSub) liveSub.textContent = "支持离线回退与服务器实时同步";
    });

  // 2. 截图标签切换
  const tabs = document.querySelectorAll(".tab-btn");
  const galleryImg = document.getElementById("galleryImage");
  const galleryCaption = document.getElementById("galleryCaption");

  tabs.forEach((btn) => {
    btn.addEventListener("click", () => {
      tabs.forEach((t) => t.classList.remove("active"));
      btn.classList.add("active");
      if (galleryImg) galleryImg.src = btn.dataset.img || "/images/home.png";
      if (galleryCaption) galleryCaption.textContent = btn.dataset.caption || "";
    });
  });

  // 3. 大图放大预览
  const lightbox = document.getElementById("lightbox");
  const lightboxImg = document.getElementById("lightboxImg");
  const lightboxClose = document.getElementById("lightboxClose");

  const openLightbox = (src) => {
    if (!lightbox || !lightboxImg) return;
    lightboxImg.src = src;
    lightbox.classList.add("open");
    lightbox.setAttribute("aria-hidden", "false");
  };
  const closeLightbox = () => {
    if (!lightbox) return;
    lightbox.classList.remove("open");
    lightbox.setAttribute("aria-hidden", "true");
  };

  document.querySelectorAll(".zoomable").forEach((img) => {
    img.addEventListener("click", () => openLightbox(img.src));
  });
  if (lightboxClose) lightboxClose.addEventListener("click", closeLightbox);
  if (lightbox) {
    lightbox.addEventListener("click", (e) => {
      if (e.target === lightbox) closeLightbox();
    });
  }
  document.addEventListener("keydown", (e) => {
    if (e.key === "Escape") closeLightbox();
  });

  // 4. 复制 SHA-256
  const copyBtn = document.getElementById("copyShaBtn");
  const shaText = document.getElementById("sha256Text");
  if (copyBtn && shaText) {
    copyBtn.addEventListener("click", () => {
      const value = shaText.textContent.trim();
      navigator.clipboard?.writeText(value).then(() => {
        copyBtn.textContent = "已复制";
        setTimeout(() => (copyBtn.textContent = "复制"), 1800);
      });
    });
  }
})();
