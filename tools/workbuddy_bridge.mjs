#!/usr/bin/env node
/**
 * travel_system 本地 WorkBuddy 模型反向代理接入层（纯 Node.js 标准库，零外部依赖）
 *
 * 设计参考：dsh-connect-workbuddy 的本机凭据定位、at-rest 字段解密、loopback 代理安全校验、
 * 上游请求头构造、SSE 流式转发与错误映射逻辑；仅保留本机自用必需能力，不包含账号池、签到、
 * 对外分发或计费账本等无关模块，且严格只读，不修改 WorkBuddy 客户端目录或文件。
 *
 * 暴露本机 OpenAI 兼容接口（仅绑定 127.0.0.1）：
 *   GET  /healthz                  健康与本机 WorkBuddy 状态探测
 *   GET  /v1/models                拉取本机 WorkBuddy 可用对话 + 图像/视频模型列表
 *   POST /v1/chat/completions      转发对话请求（支持 stream=true SSE 流式 & stream=false 聚合）
 *   POST /v1/images/generations    转发文生图请求（返回 OpenAI 兼容 {created, data:[{url|b64_json}]}）
 *   POST /v1/videos/generations    提交文生视频任务（返回 {id, model, status}）
 *   POST /v1/videos/tasks          查询文生视频任务状态（返回 {id, status, data:[{url}]}）
 */

import { execFile, execFileSync } from "node:child_process";
import { createDecipheriv, createHash, randomUUID, timingSafeEqual } from "node:crypto";
import { existsSync, readdirSync, readFileSync } from "node:fs";
import { createServer } from "node:http";
import { homedir } from "node:os";
import { dirname, join, resolve, win32 } from "node:path";
import { fileURLToPath } from "node:url";

const __dirname = dirname(fileURLToPath(import.meta.url));
const PROJECT_ROOT = resolve(__dirname, "..");

// ============================================================================
// 1. 常量定义（来自 dsh-connect-workbuddy 源码核验）
// ============================================================================

const CN_CHAT_BASE = "https://copilot.tencent.com";
const CN_ORIGIN_BASE = "https://www.codebuddy.cn";
const GLOBAL_BASE = "https://www.workbuddy.ai";

const CHAT_PATH = "/v2/chat/completions";
const CONFIG_V3_PATH = "/v3/config";
const CONFIG_V2_FALLBACK_PATH = "/v2/enterprises/personal/models";
const IMAGE_GENERATIONS_PATH = "/v2/images/generations";
const VIDEO_GENERATIONS_PATH = "/v2/videos/generations";
const VIDEO_TASKS_PATH = "/v2/videos/tasks";

const CLIENT_UA = "CLI/2.63.2 CodeBuddy/2.63.2";
const PRODUCT_UA = "WorkBuddy/5.8.3 WorkBuddy/5.8.3 CLI/2.161.0";
const APP_CHANNEL_UA = "WorkBuddy/5.8.3";
const GLOBAL_DESKTOP_UA = "WorkBuddy/5.13.4 workbuddy-ai/5.13.4 CLI/2.185.0";
const APP_VERSION = "5.8.3";
const ATTRIBUTION_CLIENT_NAME = "WorkBuddy";

const WORKBUDDY_LIVE_FILENAMES = ["workbuddy-desktop.info", "workbuddy-desktop-ai.info"];
const APP_EXECUTABLE_NAMES = ["WorkBuddy.exe", "WorkBuddyAI.exe"];
const VERSIONED_EXECUTABLE_NAMES = [
    "WorkBuddy-app.exe",
    "WorkBuddyAI-app.exe",
    "WorkBuddy.exe",
    "WorkBuddyAI.exe",
];
const WINDOWS_APP_SUBDIRECTORIES = [
    ["Programs", "WorkBuddy"],
    ["WorkBuddy"],
    ["Programs", "WorkBuddyAI"],
    ["WorkBuddyAI"],
];

const AAD_DOMAIN = Buffer.from("WB-AAD\0", "ascii");
const FIELD_FORMAT_ID = "WBEV1";
const SYMMETRIC_SCHEME = "sym-v1";
const FIELD_FRAMING_CODE = 2;

const REQUEST_BODY_LIMIT = 64 * 1024 * 1024; // 64 MiB
const ERROR_BODY_LIMIT = 4096;
const KEY_FETCH_TIMEOUT_MS = 10_000;
const REGISTRY_TIMEOUT_MS = 10_000;
const CATALOG_CACHE_TTL_MS = 5 * 60 * 1000;

const IMAGE_MODEL_NO_WATERMARK = "hunyuan-image-v3.0";
const MEDIA_TAGS = ["text-to-image", "image-to-image", "text-to-video", "image-to-video"];

const KIND_STATUS = {
    hard_credit: 402,
    soft_rate: 429,
    model_busy: 429,
    model_queue: 429,
    model_tier: 400,
    model_not_found: 404,
    not_found: 404,
    session_dead: 401,
    gateway_auth: 401,
    policy_reject: 403,
    account_restricted: 403,
    channel_reject: 400,
    client: 400,
    server: 502,
    timeout: 504,
};

// ============================================================================
// 2. 配置加载（CLI > 环境变量 > config/workbuddy.json > 默认值）
// ============================================================================

function nonEmpty(v) {
    return typeof v === "string" && v.trim() !== "" ? v.trim() : undefined;
}

function parseBool(v, fallback) {
    if (typeof v === "boolean") return v;
    if (typeof v === "string") {
        const s = v.trim().toLowerCase();
        if (["1", "true", "yes", "on"].includes(s)) return true;
        if (["0", "false", "no", "off"].includes(s)) return false;
    }
    return fallback;
}

function parseIntSafe(v, fallback, min = 1, max = 3_600_000) {
    const n = Number(v);
    if (!Number.isFinite(n)) return fallback;
    const i = Math.trunc(n);
    if (i < min || i > max) return fallback;
    return i;
}

function parseCliArgs(argv) {
    const out = {};
    for (let i = 0; i < argv.length; i += 1) {
        const arg = argv[i];
        if (!arg.startsWith("--")) continue;
        const eq = arg.indexOf("=");
        let key;
        let val;
        if (eq > 0) {
            key = arg.slice(2, eq);
            val = arg.slice(eq + 1);
        } else {
            key = arg.slice(2);
            const next = argv[i + 1];
            if (next !== undefined && !next.startsWith("--")) {
                val = next;
                i += 1;
            } else {
                val = "true";
            }
        }
        out[key] = val;
    }
    return out;
}

export function loadBridgeConfig(argv = process.argv.slice(2), env = process.env) {
    const cli = parseCliArgs(argv);
    const configPath = resolve(
        PROJECT_ROOT,
        cli.config || nonEmpty(env.WORKBUDDY_BRIDGE_CONFIG) || "config/workbuddy.json",
    );
    let fileCfg = {};
    if (existsSync(configPath)) {
        try {
            const parsed = JSON.parse(readFileSync(configPath, "utf8"));
            if (parsed && typeof parsed === "object" && !Array.isArray(parsed)) {
                fileCfg = parsed;
            }
        } catch (err) {
            console.error(`[workbuddy-bridge] 读取配置文件失败 (${configPath}): ${err.message}`);
        }
    }

    const rawHost = cli.host || nonEmpty(env.WORKBUDDY_BRIDGE_HOST) || nonEmpty(fileCfg.host) || "127.0.0.1";
    if (rawHost !== "127.0.0.1" && rawHost !== "localhost" && rawHost !== "::1") {
        throw new Error(`安全限制：本机接入层仅允许绑定回环地址（127.0.0.1 / localhost / ::1），拒绝 host="${rawHost}"`);
    }

    const regionRaw = (cli.region || nonEmpty(env.WORKBUDDY_REGION) || nonEmpty(fileCfg.region) || "auto").toLowerCase();
    const region = ["auto", "cn", "global"].includes(regionRaw) ? regionRaw : "auto";

    // 忽略示例占位符 token
    let proxyToken = cli.token ?? nonEmpty(env.WORKBUDDY_BRIDGE_TOKEN) ?? nonEmpty(fileCfg.proxyToken) ?? "";
    if (/^<.*>$/.test(proxyToken)) proxyToken = "";

    return {
        configPath,
        host: rawHost === "localhost" ? "127.0.0.1" : rawHost,
        port: parseIntSafe(cli.port ?? env.WORKBUDDY_BRIDGE_PORT ?? fileCfg.port, 18765, 0, 65535),
        proxyToken,
        region,
        authFile: cli["auth-file"] || nonEmpty(env.WORKBUDDY_AUTH_FILE) || nonEmpty(fileCfg.authFile) || "",
        appExecutable:
            cli["app-executable"] || nonEmpty(env.WORKBUDDY_APP_EXECUTABLE) || nonEmpty(fileCfg.appExecutable) || "",
        cnBase: nonEmpty(env.WORKBUDDY_CN_BASE) || nonEmpty(fileCfg.cnBase) || "",
        requireRunning: parseBool(
            cli["require-running"] ?? env.WORKBUDDY_REQUIRE_RUNNING ?? fileCfg.requireRunning,
            false,
        ),
        chatTimeoutMs: parseIntSafe(env.WORKBUDDY_TIMEOUT_MS ?? fileCfg.chatTimeoutMs, 60_000, 1000, 600_000),
        jsonTimeoutMs: parseIntSafe(env.WORKBUDDY_JSON_TIMEOUT_MS ?? fileCfg.jsonTimeoutMs, 30_000, 1000, 120_000),
        imageTimeoutMs: parseIntSafe(env.WORKBUDDY_IMAGE_TIMEOUT_MS ?? fileCfg.imageTimeoutMs, 180_000, 5000, 600_000),
        videoTimeoutMs: parseIntSafe(env.WORKBUDDY_VIDEO_TIMEOUT_MS ?? fileCfg.videoTimeoutMs, 600_000, 5000, 1_200_000),
        privateData: parseBool(env.WORKBUDDY_PRIVATE_DATA ?? fileCfg.privateData, false),
    };
}

// ============================================================================
// 3. 本机 WorkBuddy 定位、进程探测与内存级 at-rest 解密（严格只读）
// ============================================================================

function isWorkBuddyProcessRunning(platform = process.platform) {
    try {
        if (platform === "win32") {
            const out = execFileSync("tasklist", ["/FO", "CSV", "/NH"], {
                encoding: "utf8",
                windowsHide: true,
                timeout: 5000,
                maxBuffer: 4 * 1024 * 1024,
            });
            return /"(?:WorkBuddy|WorkBuddy-app|WorkBuddyAI|WorkBuddyAI-app)\.exe"/i.test(out);
        }
        const out = execFileSync("pgrep", ["-if", "workbuddy"], {
            encoding: "utf8",
            timeout: 3000,
        });
        return out.trim().length > 0;
    } catch {
        return false;
    }
}

function encodeUint32(value) {
    const b = Buffer.allocUnsafe(4);
    b.writeUInt32BE(value);
    return b;
}

function encodeLengthPrefixed(str) {
    const b = Buffer.from(str, "utf8");
    return Buffer.concat([encodeUint32(b.length), b]);
}

function fieldAad(keyId, suite, scheme = SYMMETRIC_SCHEME) {
    if (!/^[0-9a-f]{16}$/u.test(keyId)) {
        throw new Error("workbuddy: 凭据信封 keyId 格式非法");
    }
    return Buffer.concat([
        AAD_DOMAIN,
        Buffer.from([1]),
        encodeLengthPrefixed(FIELD_FORMAT_ID),
        encodeLengthPrefixed(scheme),
        encodeUint32(suite),
        encodeLengthPrefixed(keyId),
        Buffer.from([FIELD_FRAMING_CODE]),
        Buffer.from([0]),
        Buffer.from([0]),
    ]);
}

function isEncryptedFieldWrapper(v) {
    if (!v || typeof v !== "object" || Array.isArray(v)) return false;
    const keys = Object.keys(v).sort();
    return keys.length === 2 && keys[0] === "$wbEncrypted" && keys[1] === "envelope" && v.$wbEncrypted === 1 && typeof v.envelope === "string";
}

function deriveAtRestKey(payloadJson) {
    const parsed = JSON.parse(payloadJson);
    const secret = parsed && typeof parsed === "object" ? parsed.atRestSecretKey : undefined;
    if (typeof secret !== "string" || secret === "") {
        throw new Error("workbuddy: 未从桌面端获取到有效的 atRestSecretKey");
    }
    return createHash("sha256").update(secret, "utf8").digest();
}

function deriveAtRestKeyId(key) {
    return createHash("sha256").update(key).digest("hex").slice(0, 16);
}

function openEncryptedField(wrapper, key) {
    const envObj = JSON.parse(Buffer.from(wrapper.envelope, "base64").toString("utf8"));
    const { suite, keyId, nonce, authTag, ciphertext } = envObj;
    if (
        typeof suite !== "number" ||
        typeof keyId !== "string" ||
        typeof nonce !== "string" ||
        typeof authTag !== "string" ||
        typeof ciphertext !== "string"
    ) {
        throw new Error("workbuddy: 凭据加密信封缺少必要字段");
    }
    const expectedKeyId = deriveAtRestKeyId(key);
    if (keyId !== expectedKeyId) {
        const err = new Error(`workbuddy: 密钥标识不匹配 (envelope=${keyId}, current=${expectedKeyId})`);
        err.code = "KEY_ID_MISMATCH";
        throw err;
    }
    const decipher = createDecipheriv("aes-256-gcm", key, Buffer.from(nonce, "base64"), { authTagLength: 16 });
    decipher.setAAD(fieldAad(keyId, suite));
    decipher.setAuthTag(Buffer.from(authTag, "base64"));
    return Buffer.concat([decipher.update(Buffer.from(ciphertext, "base64")), decipher.final()]).toString("utf8");
}

function resolveVersionedWindowsExecutable(executable) {
    const installDir = win32.dirname(executable);
    if (existsSync(win32.join(installDir, "resources", "app.asar"))) return executable;
    const versionsDir = win32.join(installDir, "versions");

    try {
        const recordPath = win32.join(installDir, "activation.record");
        if (existsSync(recordPath)) {
            const ver = readFileSync(recordPath, "utf8").split(/\r?\n/u)[3]?.trim();
            if (ver && /^\d[\w.\-+]*$/u.test(ver)) {
                for (const name of VERSIONED_EXECUTABLE_NAMES) {
                    const cand = win32.join(versionsDir, ver, name);
                    if (existsSync(cand)) return cand;
                }
            }
        }
    } catch {}

    let entries = [];
    try {
        entries = readdirSync(versionsDir);
    } catch {
        return executable;
    }
    for (const entry of entries) {
        const layoutFile = win32.join(versionsDir, entry, ".versioned-layout-complete.json");
        if (!existsSync(layoutFile)) continue;
        try {
            const parsed = JSON.parse(readFileSync(layoutFile, "utf8"));
            if (typeof parsed.version !== "string" || typeof parsed.executable !== "string") continue;
            const base = win32.basename(parsed.executable);
            if (!VERSIONED_EXECUTABLE_NAMES.some((n) => n.toLowerCase() === base.toLowerCase())) continue;
            const cand = win32.join(versionsDir, parsed.version, base);
            if (existsSync(cand)) return cand;
        } catch {}
    }
    for (const entry of [...entries].sort((a, b) => b.localeCompare(a, undefined, { numeric: true }))) {
        if (entry.startsWith(".")) continue;
        if (!existsSync(win32.join(versionsDir, entry, "resources", "app.asar"))) continue;
        for (const name of VERSIONED_EXECUTABLE_NAMES) {
            const cand = win32.join(versionsDir, entry, name);
            if (existsSync(cand)) return cand;
        }
    }
    return executable;
}

function queryWindowsRegistryExecutables() {
    if (process.platform !== "win32") return [];
    const hives = [
        "HKCU\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall",
        "HKLM\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall",
        "HKLM\\SOFTWARE\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\Uninstall",
    ];
    const results = [];
    for (const root of hives) {
        try {
            const out = execFileSync("reg", ["query", root, "/s", "/f", "WorkBuddy", "/t", "REG_SZ"], {
                encoding: "utf8",
                windowsHide: true,
                timeout: REGISTRY_TIMEOUT_MS,
            });
            for (const line of out.split(/\r?\n/u)) {
                const mIcon = /^\s*DisplayIcon\s+REG_SZ\s+(.*?)\s*$/u.exec(line);
                if (mIcon) {
                    const clean = mIcon[1].trim().replace(/^"([^"]+)".*$/, "$1").replace(/,\s*-?\d+\s*$/, "");
                    const base = win32.basename(clean).toLowerCase();
                    if (VERSIONED_EXECUTABLE_NAMES.some((n) => n.toLowerCase() === base)) results.push(clean);
                }
                const mLoc = /^\s*InstallLocation\s+REG_SZ\s+(.*?)\s*$/u.exec(line);
                if (mLoc) {
                    const dir = mLoc[1].trim().replace(/^"([^"]+)".*$/, "$1");
                    if (dir) {
                        for (const name of APP_EXECUTABLE_NAMES) results.push(win32.join(dir, name));
                    }
                }
            }
            if (results.length > 0) break;
        } catch {}
    }
    return [...new Set(results)];
}

function findWorkBuddyExecutable(explicitPath = "", env = process.env) {
    if (explicitPath) {
        if (existsSync(explicitPath)) {
            return process.platform === "win32" ? resolveVersionedWindowsExecutable(explicitPath) : explicitPath;
        }
        return undefined;
    }

    // 若当前脚本本身即运行在 WorkBuddy 自带 Electron 运行时（ELECTRON_RUN_AS_NODE=1）下，优先复用当前可执行文件
    const selfBase = (process.platform === "win32" ? win32.basename(process.execPath) : process.execPath.split("/").pop() || "").toLowerCase();
    if (selfBase.includes("workbuddy") && existsSync(process.execPath)) {
        return process.execPath;
    }

    const candidates = [];
    if (process.platform === "win32") {
        const bases = [nonEmpty(env.LOCALAPPDATA), nonEmpty(env.ProgramFiles), nonEmpty(env["ProgramFiles(x86)"])].filter(Boolean);
        for (const base of bases) {
            for (const sub of WINDOWS_APP_SUBDIRECTORIES) {
                for (const name of APP_EXECUTABLE_NAMES) {
                    candidates.push(win32.join(base, ...sub, name));
                }
            }
        }
        for (const c of candidates) {
            if (existsSync(c)) return resolveVersionedWindowsExecutable(c);
        }
        for (const regCand of queryWindowsRegistryExecutables()) {
            if (existsSync(regCand)) return resolveVersionedWindowsExecutable(regCand);
        }
    } else if (process.platform === "darwin") {
        for (const root of ["/Applications", join(homedir(), "Applications")]) {
            for (const bundle of ["WorkBuddy.app", "WorkBuddy AI.app"]) {
                const plistPath = join(root, bundle, "Contents", "Info.plist");
                if (!existsSync(plistPath)) continue;
                try {
                    const plist = readFileSync(plistPath, "utf8");
                    const execName = /<key>\s*CFBundleExecutable\s*<\/key>\s*<string>([^<]+)<\/string>/u.exec(plist)?.[1]?.trim();
                    if (execName) {
                        const bin = join(root, bundle, "Contents", "MacOS", execName);
                        if (existsSync(bin)) return bin;
                    }
                } catch {}
            }
        }
    } else {
        for (const cand of [
            "/opt/WorkBuddy/workbuddy",
            "/opt/WorkBuddy/WorkBuddy",
            "/usr/bin/workbuddy",
            join(homedir(), ".local", "share", "WorkBuddy", "workbuddy"),
        ]) {
            if (existsSync(cand)) return cand;
        }
    }
    return undefined;
}

function tryFetchAtRestKeyInProcess() {
    try {
        if (typeof process._linkedBinding === "function") {
            const binding = process._linkedBinding("electron_browser_workbuddy_storage");
            if (binding && typeof binding.loggerGet === "function") {
                const payload = String(binding.loggerGet() || "").trim();
                if (payload) return payload;
            }
        }
    } catch {}
    return undefined;
}

function fetchAtRestKeyPayload(executable) {
    const direct = tryFetchAtRestKeyInProcess();
    if (direct) return Promise.resolve(direct);

    return new Promise((resolvePromise, rejectPromise) => {
        execFile(
            executable,
            [
                "-e",
                "try{process.stdout.write(process._linkedBinding('electron_browser_workbuddy_storage').loggerGet())}catch(e){process.exitCode=3;process.stderr.write(String(e&&e.message||e))}",
            ],
            {
                env: { ...process.env, ELECTRON_RUN_AS_NODE: "1" },
                timeout: KEY_FETCH_TIMEOUT_MS,
                windowsHide: true,
                maxBuffer: 1024 * 1024,
            },
            (err, stdout, stderr) => {
                if (err) {
                    rejectPromise(new Error(`读取本机 WorkBuddy 解密密钥失败: ${stderr.trim() || err.message}`));
                    return;
                }
                const payload = stdout.trim();
                if (!payload) {
                    rejectPromise(new Error("本机 WorkBuddy 返回了空的密钥载荷"));
                    return;
                }
                resolvePromise(payload);
            },
        );
    });
}

function defaultDesktopAuthCandidates(explicitAuthFile = "", env = process.env) {
    if (explicitAuthFile) return [explicitAuthFile];
    const home = homedir();
    const dirs = [];
    if (process.platform === "win32") {
        const local = nonEmpty(env.LOCALAPPDATA) || join(home, "AppData", "Local");
        const roaming = nonEmpty(env.APPDATA) || join(home, "AppData", "Roaming");
        dirs.push(
            join(home, ".workbuddy", "auth"),
            join(local, "CodeBuddyExtension", "Data", "Public", "auth"),
            join(roaming, "CodeBuddyExtension", "Data", "Public", "auth"),
        );
    } else if (process.platform === "darwin") {
        dirs.push(
            join(home, ".workbuddy", "auth"),
            join(home, "Library", "Application Support", "CodeBuddyExtension", "Data", "Public", "auth"),
        );
    } else {
        const cfgHome = nonEmpty(env.XDG_CONFIG_HOME) || join(home, ".config");
        const dataHome = nonEmpty(env.XDG_DATA_HOME) || join(home, ".local", "share");
        dirs.push(
            join(home, ".workbuddy", "auth"),
            join(cfgHome, "CodeBuddyExtension", "Data", "Public", "auth"),
            join(dataHome, "CodeBuddyExtension", "Data", "Public", "auth"),
        );
    }
    const files = [];
    for (const dir of dirs) {
        for (const name of WORKBUDDY_LIVE_FILENAMES) {
            files.push(join(dir, name));
        }
    }
    return files;
}

function expiryToMs(v) {
    if (typeof v !== "number" || !Number.isFinite(v) || v <= 0) return 0;
    return v > 1e12 ? v : v * 1000;
}

function regionOf(domain = "") {
    const s = domain.trim().toLowerCase();
    if (s === "workbuddy.ai" || s.endsWith(".workbuddy.ai")) return "global";
    if (s === "codebuddy.ai" || s.endsWith(".codebuddy.ai")) return "global";
    return "cn";
}

function globalBase(domain = "") {
    const s = domain.trim().toLowerCase();
    if (s === "codebuddy.ai" || s.endsWith(".codebuddy.ai")) return "https://www.codebuddy.ai";
    return GLOBAL_BASE;
}

function chatBase(credential, cnBaseOverride = "") {
    if (regionOf(credential.domain) === "global") return globalBase(credential.domain);
    return cnBaseOverride || CN_CHAT_BASE;
}

function originReferer(credential) {
    return regionOf(credential.domain) === "global" ? globalBase(credential.domain) : CN_ORIGIN_BASE;
}

function hasEncryptedFields(doc) {
    const auth = doc?.auth && typeof doc.auth === "object" ? doc.auth : doc;
    const acc = doc?.account && typeof doc.account === "object" ? doc.account : doc;
    return [auth?.accessToken, auth?.refreshToken, auth?.domain, acc?.uid, acc?.enterpriseId, acc?.nickname].some(
        isEncryptedFieldWrapper,
    );
}

function readField(v, key, optional = false) {
    if (typeof v === "string") return v === "" && optional ? undefined : v;
    if (!isEncryptedFieldWrapper(v)) return undefined;
    if (!key) return undefined;
    try {
        return openEncryptedField(v, key);
    } catch (err) {
        if (optional) return undefined;
        throw err;
    }
}

class LocalCredentialResolver {
    constructor(cfg) {
        this.cfg = cfg;
        this.cachedKey = undefined;
        this.cachedExecutable = undefined;
    }

    async getAtRestKey(forceRefresh = false) {
        if (!forceRefresh && this.cachedKey) return this.cachedKey;
        const directPayload = tryFetchAtRestKeyInProcess();
        if (directPayload) {
            this.cachedKey = deriveAtRestKey(directPayload);
            return this.cachedKey;
        }
        const exe = this.cachedExecutable || findWorkBuddyExecutable(this.cfg.appExecutable);
        if (!exe) {
            throw new Error(
                "未在本机找到 WorkBuddy 桌面客户端可执行文件（用于解密加密凭据），请确认已安装 WorkBuddy 或设置 WORKBUDDY_APP_EXECUTABLE",
            );
        }
        this.cachedExecutable = exe;
        const payload = await fetchAtRestKeyPayload(exe);
        this.cachedKey = deriveAtRestKey(payload);
        return this.cachedKey;
    }

    async resolve() {
        const candidates = defaultDesktopAuthCandidates(this.cfg.authFile);
        const existingFiles = candidates.filter((p) => {
            try {
                return existsSync(p);
            } catch {
                return false;
            }
        });

        if (existingFiles.length === 0) {
            const err = new Error(
                `未找到本机 WorkBuddy 登录凭据文件（已探测：${candidates.slice(0, 3).join("；")}）。请先打开并登录 WorkBuddy 桌面端，或在 config/workbuddy.json 中配置 authFile。`,
            );
            err.code = "AUTH_FILE_MISSING";
            err.httpStatus = 503;
            throw err;
        }

        const parsedCredentials = [];
        let lastError;
        for (const filePath of existingFiles) {
            let doc;
            try {
                doc = JSON.parse(readFileSync(filePath, "utf8"));
            } catch (e) {
                lastError = new Error(`无法解析凭据文件 ${filePath}: ${e.message}`);
                continue;
            }
            if (!doc || typeof doc !== "object" || Array.isArray(doc)) continue;

            const needsKey = hasEncryptedFields(doc);
            let key;
            if (needsKey) {
                try {
                    key = await this.getAtRestKey(false);
                } catch (e) {
                    lastError = e;
                    continue;
                }
            }

            const parseWithKey = (k) => {
                const auth = doc.auth && typeof doc.auth === "object" ? doc.auth : doc;
                const acc = doc.account && typeof doc.account === "object" ? doc.account : doc;
                const accessToken = readField(auth.accessToken, k, false);
                if (!accessToken) return undefined;
                const domain = readField(auth.domain, k, true) || "";
                const uid = readField(acc.uid, k, true) || "";
                const enterpriseId = readField(acc.enterpriseId, k, true) || "";
                const nickname = readField(acc.nickname, k, true) || "";
                const expiresAtMs = expiryToMs(auth.expiresAt);
                return {
                    accessToken,
                    domain,
                    region: regionOf(domain),
                    uid,
                    enterpriseId,
                    nickname,
                    expiresAtMs,
                    filePath,
                };
            };

            try {
                const cred = parseWithKey(key);
                if (cred) parsedCredentials.push(cred);
            } catch (e) {
                if (e.code === "KEY_ID_MISMATCH" && needsKey) {
                    try {
                        key = await this.getAtRestKey(true);
                        const cred = parseWithKey(key);
                        if (cred) parsedCredentials.push(cred);
                        continue;
                    } catch (e2) {
                        lastError = e2;
                        continue;
                    }
                }
                lastError = e;
            }
        }

        if (parsedCredentials.length === 0) {
            const err = new Error(
                lastError
                    ? `无法从本机 WorkBuddy 凭据中解出有效令牌：${lastError.message}`
                    : "本机 WorkBuddy 凭据文件中不包含有效登录令牌，请先在 WorkBuddy 桌面端完成登录。",
            );
            err.code = "NOT_SIGNED_IN";
            err.httpStatus = 401;
            throw err;
        }

        let chosen;
        if (this.cfg.region === "cn" || this.cfg.region === "global") {
            chosen = parsedCredentials.find((c) => c.region === this.cfg.region);
            if (!chosen) {
                const avail = [...new Set(parsedCredentials.map((c) => c.region))].join(", ");
                const err = new Error(
                    `配置指定区域为 "${this.cfg.region}"，但本机 WorkBuddy 当前仅发现 [${avail}] 区域凭据。请在 config/workbuddy.json 中将 region 改为 "auto" 或对应区域。`,
                );
                err.code = "REGION_MISMATCH";
                err.httpStatus = 401;
                throw err;
            }
        } else {
            chosen = parsedCredentials.find((c) => c.region === "cn") || parsedCredentials[0];
        }

        if (chosen.expiresAtMs > 0 && Date.now() >= chosen.expiresAtMs) {
            const err = new Error(
                `本机 WorkBuddy 登录令牌已过期（${new Date(chosen.expiresAtMs).toISOString()}），请打开 WorkBuddy 桌面端刷新登录后重试。`,
            );
            err.code = "TOKEN_EXPIRED";
            err.httpStatus = 401;
            throw err;
        }

        return chosen;
    }
}

// ============================================================================
// 4. 上游请求头、请求体转换与错误映射（对齐 dsh-connect-workbuddy）
// ============================================================================

function buildChatHeaders(credential, cfg) {
    const origin = originReferer(credential);
    const convReqId = randomUUID();
    const msgId = randomUUID();
    return {
        Accept: "application/json, text/plain, */*",
        "Content-Type": "application/json",
        Authorization: `Bearer ${credential.accessToken}`,
        Origin: origin,
        Referer: `${origin}/`,
        "User-Agent": CLIENT_UA,
        "X-Requested-With": "XMLHttpRequest",
        "X-CodeBuddy-Request": "1",
        "Accept-Language": credential.region === "global" ? "en-US" : "zh-CN",
        "X-Private-Data": cfg.privateData ? "true" : "false",
        ...(credential.uid ? { "X-User-Id": credential.uid } : { "X-No-User-Id": "1" }),
        ...(credential.enterpriseId ? { "X-Enterprise-Id": credential.enterpriseId } : { "X-No-Enterprise-Id": "1" }),
        ...(credential.domain ? { "X-Domain": credential.domain } : { "X-No-Department-Info": "1" }),
        "X-Agent-Purpose": "conversation",
        "X-IDE-Name": ATTRIBUTION_CLIENT_NAME,
        "X-IDE-Type": ATTRIBUTION_CLIENT_NAME,
        "X-IDE-Version": APP_VERSION,
        "X-Product": ATTRIBUTION_CLIENT_NAME,
        "X-Conversation-ID": randomUUID(),
        "X-Conversation-Request-ID": convReqId,
        "X-Root-Request-ID": convReqId,
        "X-Conversation-Message-ID": msgId,
    };
}

function buildMediaHeaders(credential, cfg) {
    const convReqId = randomUUID();
    return {
        Accept: "application/json, text/plain, */*",
        "Content-Type": "application/json",
        Authorization: `Bearer ${credential.accessToken}`,
        "User-Agent": PRODUCT_UA,
        "X-Requested-With": "XMLHttpRequest",
        "X-Private-Data": cfg.privateData ? "true" : "false",
        ...(credential.uid ? { "X-User-Id": credential.uid } : { "X-No-User-Id": "1" }),
        ...(credential.enterpriseId ? { "X-Enterprise-Id": credential.enterpriseId } : { "X-No-Enterprise-Id": "1" }),
        ...(credential.domain ? { "X-Domain": credential.domain } : { "X-No-Department-Info": "1" }),
        "X-Agent-Purpose": "conversation",
        "X-IDE-Name": ATTRIBUTION_CLIENT_NAME,
        "X-IDE-Type": ATTRIBUTION_CLIENT_NAME,
        "X-IDE-Version": APP_VERSION,
        "X-Product": ATTRIBUTION_CLIENT_NAME,
        "X-Conversation-ID": randomUUID(),
        "X-Conversation-Request-ID": convReqId,
        "X-Root-Request-ID": convReqId,
        "X-Conversation-Message-ID": randomUUID(),
    };
}

function buildCatalogHeaders(credential, userAgent) {
    const origin = originReferer(credential);
    const hasUser = Boolean(credential.uid);
    return {
        Authorization: `Bearer ${credential.accessToken}`,
        Accept: "application/json",
        Origin: origin,
        Referer: `${origin}/`,
        "User-Agent": userAgent,
        ...(hasUser ? { "X-User-Id": credential.uid } : {}),
        ...(hasUser && credential.enterpriseId
            ? { "X-Enterprise-Id": credential.enterpriseId, "X-Tenant-Id": credential.enterpriseId }
            : {}),
        ...(credential.domain ? { "X-Domain": credential.domain } : {}),
    };
}

function prepareUpstreamChatBody(inputObj) {
    const body = structuredClone(inputObj);
    // WorkBuddy 上游 /v2/chat/completions 强制要求 stream: true
    body.stream = true;
    if (Array.isArray(body.messages)) {
        for (const msg of body.messages) {
            if (msg && typeof msg === "object" && msg.role === "developer") {
                msg.role = "system";
            }
        }
        const first = body.messages[0];
        if (!first || typeof first.role !== "string" || first.role.trim().toLowerCase() !== "system") {
            body.messages.unshift({
                role: "system",
                content: "You are a helpful AI assistant.",
            });
        }
    }
    return JSON.stringify(body);
}

function parseBusinessCode(bodyText) {
    try {
        const obj = JSON.parse(bodyText);
        if (typeof obj?.code === "number") return obj.code;
        if (typeof obj?.code === "string" && /^\d+$/.test(obj.code)) return Number(obj.code);
        if (typeof obj?.error?.code === "number") return obj.error.code;
    } catch {}
    return undefined;
}

function extractUpstreamErrorMessage(bodyText) {
    try {
        const obj = JSON.parse(bodyText);
        const pick = (v) => (typeof v === "string" ? v : v && typeof v === "object" ? v.zh || v.en : undefined);
        const parts = [pick(obj?.displayMsg), pick(obj?.displayTips), pick(obj?.msg), obj?.error?.message].filter(
            (s) => typeof s === "string" && s.trim() !== "",
        );
        if (parts.length > 0) return [...new Set(parts)].join("；");
    } catch {}
    return bodyText.trim().slice(0, 320) || "上游未返回错误详情";
}

function classifyUpstreamError(status, bodyText) {
    const code = parseBusinessCode(bodyText);
    const lower = bodyText.toLowerCase();

    if (status === 402 || code === 14018 || lower.includes("credits exhausted") || bodyText.includes("额度用尽") || bodyText.includes("积分不足")) {
        return { kind: "hard_credit", status: KIND_STATUS.hard_credit, hint: "当前 WorkBuddy 账号额度不足或已用尽" };
    }
    if (code === 12153 || bodyText.includes("Offline user session not found") || status === 401) {
        return { kind: "session_dead", status: KIND_STATUS.session_dead, hint: "本机 WorkBuddy 登录态已失效，请在 WorkBuddy 桌面端重新登录" };
    }
    if (code === 11102 || lower.includes("model not found") || lower.includes("route config not found")) {
        return { kind: "model_not_found", status: KIND_STATUS.model_not_found, hint: "指定的模型不存在或当前 WorkBuddy 账号无权使用，请先拉取可用模型列表核对模型名" };
    }
    if (code === 11158) {
        return { kind: "model_tier", status: KIND_STATUS.model_tier, hint: "该模型需要更高的套餐档位或参数不受支持" };
    }
    if (code === 14003) {
        return { kind: "model_busy", status: KIND_STATUS.model_busy, hint: "WorkBuddy 上游模型当前繁忙，请稍后重试或切换其它模型" };
    }
    if (code === 6004 || status === 429) {
        return { kind: "soft_rate", status: KIND_STATUS.soft_rate, hint: "触发 WorkBuddy 限流，请稍后再试" };
    }
    if (code === 11128) {
        return { kind: "channel_reject", status: KIND_STATUS.channel_reject, hint: "请求未通过 WorkBuddy 网关渠道校验" };
    }
    if (code === 11140 || status === 403) {
        return { kind: "policy_reject", status: KIND_STATUS.policy_reject, hint: "请求被 WorkBuddy 服务端策略拒绝" };
    }
    if (status === 404) {
        return { kind: "not_found", status: KIND_STATUS.not_found, hint: "WorkBuddy 上游接口或指定模型路由不存在" };
    }
    if (status >= 500) {
        return { kind: "server", status: KIND_STATUS.server, hint: "WorkBuddy 上游服务暂时异常" };
    }
    return { kind: "client", status: KIND_STATUS.client, hint: "请求参数被 WorkBuddy 拒绝" };
}

// ============================================================================
// 5. 模型目录拉取（聊天模型 + 图像/视频媒体模型）
// ============================================================================

class CatalogCache {
    constructor(cfg) {
        this.cfg = cfg;
        this.cache = null;
    }

    async fetch(credential, signal, force = false) {
        if (
            !force &&
            this.cache &&
            this.cache.region === credential.region &&
            Date.now() - this.cache.fetchedAt < CATALOG_CACHE_TTL_MS
        ) {
            return this.cache;
        }

        const base = chatBase(credential, this.cfg.cnBase);
        const timeoutSignal = signal
            ? AbortSignal.any([signal, AbortSignal.timeout(this.cfg.jsonTimeoutMs)])
            : AbortSignal.timeout(this.cfg.jsonTimeoutMs);

        const tryRead = async (path, ua) => {
            const resp = await fetch(`${base}${path}`, {
                method: "GET",
                headers: buildCatalogHeaders(credential, ua),
                signal: timeoutSignal,
            });
            const text = await resp.text();
            if (!resp.ok) {
                throw new Error(`HTTP ${resp.status}: ${extractUpstreamErrorMessage(text)}`);
            }
            const parsed = JSON.parse(text);
            if (typeof parsed?.code === "number" && parsed.code !== 0) {
                throw new Error(`code ${parsed.code}: ${extractUpstreamErrorMessage(text)}`);
            }
            return parsed?.data && typeof parsed.data === "object" ? parsed.data : {};
        };

        let data;
        if (credential.region === "global") {
            try {
                data = await tryRead(CONFIG_V3_PATH, GLOBAL_DESKTOP_UA);
            } catch {
                data = await tryRead(CONFIG_V3_PATH, APP_CHANNEL_UA);
            }
        } else {
            try {
                data = await tryRead(CONFIG_V3_PATH, PRODUCT_UA);
            } catch {
                data = await tryRead(CONFIG_V2_FALLBACK_PATH, PRODUCT_UA);
            }
        }

        const rawModels = Array.isArray(data.models) ? data.models : [];
        const agents = data.agents && typeof data.agents === "object" ? data.agents : {};
        const cliAgentModels = Array.isArray(agents?.cli?.models) ? agents.cli.models : [];
        const cliAllowed = new Set(cliAgentModels.filter((id) => typeof id === "string" && id.trim() !== ""));

        const chatModels = [];
        const mediaModels = [];
        const seenChat = new Set();
        const seenMedia = new Set();

        for (const item of rawModels) {
            if (!item || typeof item !== "object") continue;
            const id = nonEmpty(item.id);
            if (!id || id === "auto") continue;
            const name = nonEmpty(item.name) || id;
            const tags = Array.isArray(item.tags) ? item.tags.filter((t) => typeof t === "string") : [];
            const isMedia = tags.some((t) => MEDIA_TAGS.includes(t));

            if (isMedia) {
                if (!seenMedia.has(id)) {
                    seenMedia.add(id);
                    mediaModels.push({
                        id,
                        name,
                        tags,
                        videoGeneration: item.videoGeneration && typeof item.videoGeneration === "object" ? item.videoGeneration : undefined,
                    });
                }
            } else {
                const inCli = cliAllowed.size === 0 || cliAllowed.has(id);
                if (inCli && !seenChat.has(id)) {
                    seenChat.add(id);
                    chatModels.push({ id, name, tags: ["chat"] });
                }
            }
        }

        const hasT2I = mediaModels.some((m) => m.tags.includes("text-to-image"));
        if (credential.region === "cn" && hasT2I && !seenMedia.has(IMAGE_MODEL_NO_WATERMARK)) {
            seenMedia.add(IMAGE_MODEL_NO_WATERMARK);
            mediaModels.push({
                id: IMAGE_MODEL_NO_WATERMARK,
                name: "Hunyuan Image v3.0 (无水印)",
                tags: ["text-to-image"],
            });
        }

        const allModels = [
            ...chatModels.map((m) => ({
                id: m.id,
                object: "model",
                created: 0,
                owned_by: `workbuddy-${credential.region}`,
                display_name: m.name,
                capabilities: ["chat"],
            })),
            ...mediaModels.map((m) => ({
                id: m.id,
                object: "model",
                created: 0,
                owned_by: `workbuddy-${credential.region}`,
                display_name: m.name,
                capabilities: m.tags,
            })),
        ];

        this.cache = {
            fetchedAt: Date.now(),
            region: credential.region,
            chatModels,
            mediaModels,
            allModels,
        };
        return this.cache;
    }
}

// ============================================================================
// 6. SSE 流式规范转发 & 非流式聚合
// ============================================================================

async function pipeUpstreamSse(upstreamResponse, res, abortSignal) {
    res.writeHead(200, {
        "Content-Type": "text/event-stream; charset=utf-8",
        "Cache-Control": "no-cache",
        Connection: "keep-alive",
        "X-Accel-Buffering": "no",
    });

    const reader = upstreamResponse.body?.getReader();
    if (!reader) {
        res.write("data: [DONE]\n\n");
        res.end();
        return;
    }

    const decoder = new TextDecoder("utf-8");
    let carry = "";
    let sawDone = false;

    const emitFrame = (rawFrame) => {
        const lines = rawFrame
            .split("\n")
            .map((l) => l.replace(/\r$/, ""))
            .filter((l) => l.startsWith("data:"));
        if (lines.length === 0) return;
        const dataPayload = lines.map((l) => l.slice(5).replace(/^ /, "")).join("\n").trim();
        if (!dataPayload) return;
        if (dataPayload === "[DONE]") {
            sawDone = true;
            res.write("data: [DONE]\n\n");
            return;
        }
        res.write(`data: ${dataPayload}\n\n`);
    };

    try {
        while (!abortSignal.aborted) {
            const { value, done } = await reader.read();
            if (done) break;
            carry += decoder.decode(value, { stream: true });
            if (carry.includes("\r")) carry = carry.replace(/\r\n/g, "\n");
            let sep;
            while ((sep = carry.indexOf("\n\n")) >= 0) {
                const frame = carry.slice(0, sep);
                carry = carry.slice(sep + 2);
                emitFrame(frame);
            }
        }
        carry += decoder.decode();
        if (carry.trim() !== "") emitFrame(carry);
        if (!sawDone && !res.writableEnded) {
            res.write("data: [DONE]\n\n");
        }
    } finally {
        try {
            reader.releaseLock();
        } catch {}
        if (!res.writableEnded) res.end();
    }
}

async function aggregateUpstreamSse(upstreamResponse, fallbackModel, abortSignal) {
    const reader = upstreamResponse.body?.getReader();
    if (!reader) {
        throw new Error("WorkBuddy 上游返回空流");
    }

    const decoder = new TextDecoder("utf-8");
    let carry = "";
    let responseId = `chatcmpl-${randomUUID()}`;
    let model = fallbackModel;
    let created = Math.floor(Date.now() / 1000);
    let content = "";
    let reasoningContent = "";
    let finishReason = "stop";
    let usage;

    const consumeFrame = (rawFrame) => {
        const dataLines = rawFrame
            .split("\n")
            .map((l) => l.replace(/\r$/, ""))
            .filter((l) => l.startsWith("data:"))
            .map((l) => l.slice(5).replace(/^ /, ""));
        if (dataLines.length === 0) return;
        const payload = dataLines.join("\n").trim();
        if (!payload || payload === "[DONE]") return;
        let parsed;
        try {
            parsed = JSON.parse(payload);
        } catch {
            return;
        }
        if (typeof parsed.id === "string" && parsed.id) responseId = parsed.id;
        if (typeof parsed.model === "string" && parsed.model) model = parsed.model;
        if (typeof parsed.created === "number" && parsed.created > 0) created = parsed.created;
        if (parsed.usage && typeof parsed.usage === "object") usage = parsed.usage;

        const choice = Array.isArray(parsed.choices) ? parsed.choices[0] : undefined;
        if (!choice || typeof choice !== "object") return;
        const delta = choice.delta || choice.message || {};
        if (typeof delta.content === "string") content += delta.content;
        if (typeof delta.reasoning_content === "string") reasoningContent += delta.reasoning_content;
        if (typeof choice.finish_reason === "string" && choice.finish_reason) {
            finishReason = choice.finish_reason;
        }
    };

    try {
        while (!abortSignal.aborted) {
            const { value, done } = await reader.read();
            if (done) break;
            carry += decoder.decode(value, { stream: true });
            if (carry.includes("\r")) carry = carry.replace(/\r\n/g, "\n");
            let sep;
            while ((sep = carry.indexOf("\n\n")) >= 0) {
                const frame = carry.slice(0, sep);
                carry = carry.slice(sep + 2);
                consumeFrame(frame);
            }
        }
        carry += decoder.decode();
        if (carry.trim() !== "") consumeFrame(carry);
    } finally {
        try {
            reader.releaseLock();
        } catch {}
    }

    const message = {
        role: "assistant",
        content,
        ...(reasoningContent ? { reasoning_content: reasoningContent } : {}),
    };
    return {
        id: responseId,
        object: "chat.completion",
        created,
        model,
        choices: [{ index: 0, message, finish_reason: finishReason }],
        ...(usage ? { usage } : {}),
    };
}

// ============================================================================
// 7. 图像 / 视频请求体构造与响应转换（对齐 src/image-gen.ts & src/video-gen.ts）
// ============================================================================

function buildWorkBuddyImageBody(model, prompt, size = "1024x1024", n = 1) {
    const body = { model, prompt, size };
    if (model.startsWith("hunyuan-")) {
        body.n = n;
        return body;
    }
    if (model.startsWith("gemini-")) return body;
    body.response_format = "b64_json";
    body.n = n;
    return body;
}

function buildWorkBuddyVideoBody(reqBody, videoConfig) {
    const seconds = Number(reqBody.seconds) || videoConfig?.defaultSeconds || 5;
    const resolution = nonEmpty(reqBody.resolution) || videoConfig?.defaultResolution;
    const aspectRatio = nonEmpty(reqBody.aspect_ratio) || "16:9";
    const imageUrl = nonEmpty(reqBody.image_url) || nonEmpty(reqBody.image);
    const extra = {
        ...(resolution ? { resolution } : {}),
        enable_audio: reqBody.enable_audio !== false,
        aspect_ratio: aspectRatio,
    };
    const body = {
        prompt: reqBody.prompt,
        model: reqBody.model,
        seconds,
        negative_prompt: typeof reqBody.negative_prompt === "string" ? reqBody.negative_prompt : "",
        watermark: true,
        extra_parameters: extra,
    };
    if (imageUrl) {
        body.image_url = imageUrl;
    }
    return body;
}

// ============================================================================
// 8. HTTP 安全校验与本地反向代理服务器
// ============================================================================

function isLoopbackHost(hostHeader) {
    if (typeof hostHeader !== "string" || hostHeader.trim() === "") return false;
    const h = hostHeader.trim().toLowerCase();
    return (
        h === "127.0.0.1" ||
        h.startsWith("127.0.0.1:") ||
        h === "localhost" ||
        h.startsWith("localhost:") ||
        h === "[::1]" ||
        h.startsWith("[::1]:")
    );
}

function isLoopbackOrigin(originHeader) {
    if (originHeader === undefined) return true;
    if (typeof originHeader !== "string") return false;
    try {
        const u = new URL(originHeader);
        return u.hostname === "127.0.0.1" || u.hostname === "localhost" || u.hostname === "::1" || u.hostname === "[::1]";
    } catch {
        return false;
    }
}

function verifyBearer(req, expectedToken) {
    if (!expectedToken) return true;
    const h = req.headers.authorization;
    if (typeof h !== "string") return false;
    const m = /^Bearer\s+(.+)$/i.exec(h.trim());
    if (!m) return false;
    const a = Buffer.from(m[1]);
    const b = Buffer.from(expectedToken);
    if (a.length !== b.length) return false;
    return timingSafeEqual(a, b);
}

function writeJson(res, status, obj) {
    const body = JSON.stringify(obj);
    res.writeHead(status, {
        "Content-Type": "application/json; charset=utf-8",
        "Content-Length": Buffer.byteLength(body),
    });
    res.end(body);
}

function writeOpenAIError(res, status, type, message, code = type) {
    writeJson(res, status, {
        error: { message, type, code },
    });
}

function readRequestBody(req) {
    return new Promise((resolvePromise, rejectPromise) => {
        const chunks = [];
        let total = 0;
        req.on("data", (chunk) => {
            total += chunk.length;
            if (total > REQUEST_BODY_LIMIT) {
                req.pause();
                const err = new Error(`请求体超出上限 (${REQUEST_BODY_LIMIT} bytes)`);
                err.httpStatus = 413;
                rejectPromise(err);
                return;
            }
            chunks.push(chunk);
        });
        req.on("end", () => resolvePromise(Buffer.concat(chunks).toString("utf8")));
        req.on("error", rejectPromise);
    });
}

export function createWorkBuddyBridgeServer(cfg) {
    const credentials = new LocalCredentialResolver(cfg);
    const catalogCache = new CatalogCache(cfg);

    const ensureWorkBuddyAvailable = async () => {
        if (cfg.requireRunning && !isWorkBuddyProcessRunning()) {
            const err = new Error("本机 WorkBuddy 桌面客户端未启动（requireRunning=true）。请先启动并登录 WorkBuddy 客户端后重试。");
            err.code = "workbuddy_not_running";
            err.httpStatus = 503;
            throw err;
        }
        return credentials.resolve();
    };

    const server = createServer(async (req, res) => {
        try {
            if (!isLoopbackHost(req.headers.host)) {
                writeOpenAIError(res, 403, "host_not_allowed", "仅允许本机回环地址 (127.0.0.1 / localhost) 访问");
                return;
            }
            if (!isLoopbackOrigin(req.headers.origin)) {
                writeOpenAIError(res, 403, "origin_not_allowed", "仅允许本机回环 Origin 访问");
                return;
            }

            const parsedUrl = new URL(req.url || "/", `http://${req.headers.host || "127.0.0.1"}`);
            const pathname = parsedUrl.pathname.replace(/\/+$/, "") || "/";

            if (req.method === "GET" && pathname === "/healthz") {
                const running = isWorkBuddyProcessRunning();
                try {
                    const cred = await ensureWorkBuddyAvailable();
                    writeJson(res, 200, {
                        ok: true,
                        service: "travel_system-workbuddy-bridge",
                        region: cred.region,
                        domain: cred.domain || (cred.region === "global" ? "www.workbuddy.ai" : "www.workbuddy.cn"),
                        account: cred.nickname || "(signed-in)",
                        authFile: cred.filePath,
                        workbuddyRunning: running,
                        requireRunning: cfg.requireRunning,
                        tokenAuthEnabled: Boolean(cfg.proxyToken),
                    });
                } catch (err) {
                    writeJson(res, err.httpStatus || 503, {
                        ok: false,
                        service: "travel_system-workbuddy-bridge",
                        workbuddyRunning: running,
                        requireRunning: cfg.requireRunning,
                        error: {
                            code: err.code || "workbuddy_unavailable",
                            message: err.message,
                        },
                    });
                }
                return;
            }

            if (!verifyBearer(req, cfg.proxyToken)) {
                writeOpenAIError(res, 401, "unauthorized", "缺少或无效的本机接入层 Authorization Bearer 令牌");
                return;
            }

            if (req.method === "GET" && pathname === "/v1/models") {
                const cred = await ensureWorkBuddyAvailable();
                const force = parsedUrl.searchParams.get("refresh") === "1";
                const filterType = (parsedUrl.searchParams.get("type") || "").toLowerCase();
                const cat = await catalogCache.fetch(cred, undefined, force);
                let data = cat.allModels;
                if (filterType === "chat") {
                    data = data.filter((m) => m.capabilities.includes("chat"));
                } else if (filterType === "image") {
                    data = data.filter((m) => m.capabilities.includes("text-to-image"));
                } else if (filterType === "video") {
                    data = data.filter((m) => m.capabilities.includes("text-to-video"));
                } else if (filterType === "media") {
                    data = data.filter((m) => !m.capabilities.includes("chat"));
                }
                writeJson(res, 200, { object: "list", region: cred.region, data });
                return;
            }

            if (req.method === "POST" && pathname === "/v1/chat/completions") {
                const rawBody = await readRequestBody(req);
                let parsed;
                try {
                    parsed = JSON.parse(rawBody);
                } catch {
                    writeOpenAIError(res, 400, "invalid_request_error", "请求体不是合法 JSON");
                    return;
                }
                if (!parsed || typeof parsed !== "object" || !Array.isArray(parsed.messages) || parsed.messages.length === 0) {
                    writeOpenAIError(res, 400, "invalid_request_error", "请求体必须包含非空 messages 数组");
                    return;
                }
                const requestedModel = nonEmpty(parsed.model);
                if (!requestedModel) {
                    writeOpenAIError(res, 400, "invalid_request_error", "请求体缺少 model 字段");
                    return;
                }

                const cred = await ensureWorkBuddyAvailable();
                const wantStream = parsed.stream === true;
                const upstreamBody = prepareUpstreamChatBody(parsed);
                const controller = new AbortController();
                res.on("close", () => {
                    if (!res.writableEnded) controller.abort();
                });

                try {
                    const cat = await catalogCache.fetch(cred, controller.signal);
                    if (cat.chatModels.length > 0 && !cat.chatModels.some((m) => m.id === requestedModel)) {
                        const sample = cat.chatModels.slice(0, 8).map((m) => m.id).join(", ");
                        writeOpenAIError(
                            res,
                            404,
                            "model_not_found",
                            `WorkBuddy (${cred.region}) 目录中不存在对话模型「${requestedModel}」。可用示例：${sample}`,
                        );
                        return;
                    }
                } catch {
                    // 目录探活失败不阻断，交由上游真实判定
                }

                const headers = buildChatHeaders(cred, cfg);
                const upstreamUrl = `${chatBase(cred, cfg.cnBase)}${CHAT_PATH}`;
                const timeoutTimer = setTimeout(() => controller.abort(new Error("timeout")), cfg.chatTimeoutMs);
                let upstreamResp;
                try {
                    upstreamResp = await fetch(upstreamUrl, {
                        method: "POST",
                        headers,
                        body: upstreamBody,
                        signal: controller.signal,
                    });
                } catch (err) {
                    clearTimeout(timeoutTimer);
                    if (controller.signal.aborted && String(controller.signal.reason || "").includes("timeout")) {
                        writeOpenAIError(res, 504, "timeout", `连接 WorkBuddy 上游超时（${cfg.chatTimeoutMs / 1000} 秒）`);
                        return;
                    }
                    writeOpenAIError(res, 502, "upstream_transport_error", `请求 WorkBuddy 上游失败：${err.message}`);
                    return;
                }

                if (!upstreamResp.ok) {
                    clearTimeout(timeoutTimer);
                    const errText = (await upstreamResp.text()).slice(0, ERROR_BODY_LIMIT);
                    const info = classifyUpstreamError(upstreamResp.status, errText);
                    const detail = extractUpstreamErrorMessage(errText);
                    writeOpenAIError(res, info.status, info.kind, `${info.hint}（上游 HTTP ${upstreamResp.status}：${detail}）`);
                    return;
                }

                if (wantStream) {
                    clearTimeout(timeoutTimer);
                    await pipeUpstreamSse(upstreamResp, res, controller.signal);
                } else {
                    try {
                        const aggregated = await aggregateUpstreamSse(upstreamResp, requestedModel, controller.signal);
                        clearTimeout(timeoutTimer);
                        writeJson(res, 200, aggregated);
                    } catch (err) {
                        clearTimeout(timeoutTimer);
                        writeOpenAIError(res, 502, "upstream_stream_error", `解析 WorkBuddy 响应流失败：${err.message}`);
                    }
                }
                return;
            }

            if (req.method === "POST" && pathname === "/v1/images/generations") {
                const rawBody = await readRequestBody(req);
                let parsed;
                try {
                    parsed = JSON.parse(rawBody);
                } catch {
                    writeOpenAIError(res, 400, "invalid_request_error", "请求体不是合法 JSON");
                    return;
                }
                const prompt = nonEmpty(parsed?.prompt);
                if (!prompt) {
                    writeOpenAIError(res, 400, "invalid_request_error", "文生图请求缺少 prompt 字段");
                    return;
                }

                const cred = await ensureWorkBuddyAvailable();
                const cat = await catalogCache.fetch(cred);
                const t2iModels = cat.mediaModels.filter((m) => m.tags.includes("text-to-image"));
                let targetModel = nonEmpty(parsed.model);
                if (!targetModel) {
                    targetModel = t2iModels[0]?.id;
                }
                if (!targetModel || (t2iModels.length > 0 && !t2iModels.some((m) => m.id === targetModel))) {
                    const known = t2iModels.map((m) => m.id).join(", ") || "（该区域暂无可用生图模型）";
                    writeOpenAIError(
                        res,
                        400,
                        "model_not_found",
                        `WorkBuddy (${cred.region}) 目录中不存在文生图模型「${targetModel || ""}」。可用：${known}`,
                    );
                    return;
                }

                const size = nonEmpty(parsed.size) || "1024x1024";
                const n = parseIntSafe(parsed.n, 1, 1, 4);
                const upstreamUrl = `${chatBase(cred, cfg.cnBase)}${IMAGE_GENERATIONS_PATH}`;
                const resp = await fetch(upstreamUrl, {
                    method: "POST",
                    headers: buildMediaHeaders(cred, cfg),
                    body: JSON.stringify(buildWorkBuddyImageBody(targetModel, prompt, size, n)),
                    signal: AbortSignal.timeout(cfg.imageTimeoutMs),
                });
                const text = await resp.text();
                if (!resp.ok) {
                    const info = classifyUpstreamError(resp.status, text);
                    writeOpenAIError(res, info.status, info.kind, `WorkBuddy 文生图失败：${info.hint}（${extractUpstreamErrorMessage(text)}）`);
                    return;
                }
                let envJson;
                try {
                    envJson = JSON.parse(text);
                } catch {
                    writeOpenAIError(res, 502, "upstream_invalid_json", `WorkBuddy 生图接口返回非 JSON：${text.slice(0, 200)}`);
                    return;
                }
                if (typeof envJson?.code === "number" && envJson.code !== 0) {
                    writeOpenAIError(res, 400, "upstream_rejected", `WorkBuddy 生图被拒绝（code ${envJson.code}）：${extractUpstreamErrorMessage(text)}`);
                    return;
                }
                const inner = envJson?.data && typeof envJson.data === "object" ? envJson.data : {};
                const items = Array.isArray(inner.data) ? inner.data : [];
                if (items.length === 0) {
                    writeOpenAIError(res, 502, "empty_result", "WorkBuddy 生图返回成功但 data 列表为空");
                    return;
                }
                writeJson(res, 200, {
                    created: typeof inner.created === "number" ? inner.created : Math.floor(Date.now() / 1000),
                    model: targetModel,
                    data: items,
                    ...(inner.usage ? { usage: inner.usage } : {}),
                });
                return;
            }

            if (req.method === "POST" && pathname === "/v1/videos/generations") {
                const rawBody = await readRequestBody(req);
                let parsed;
                try {
                    parsed = JSON.parse(rawBody);
                } catch {
                    writeOpenAIError(res, 400, "invalid_request_error", "请求体不是合法 JSON");
                    return;
                }
                const prompt = nonEmpty(parsed?.prompt);
                if (!prompt) {
                    writeOpenAIError(res, 400, "invalid_request_error", "文生视频请求缺少 prompt 字段");
                    return;
                }

                const cred = await ensureWorkBuddyAvailable();
                const cat = await catalogCache.fetch(cred);
                const t2vModels = cat.mediaModels.filter((m) => m.tags.includes("text-to-video"));
                const targetModelId = nonEmpty(parsed.model) || t2vModels[0]?.id;
                const matchedModel = t2vModels.find((m) => m.id === targetModelId);
                if (!targetModelId || (t2vModels.length > 0 && !matchedModel)) {
                    const known = t2vModels.map((m) => m.id).join(", ") || "（该区域暂无可用视频模型）";
                    writeOpenAIError(
                        res,
                        400,
                        "model_not_found",
                        `WorkBuddy (${cred.region}) 目录中不存在文生视频模型「${targetModelId || ""}」。可用：${known}`,
                    );
                    return;
                }

                const upstreamUrl = `${chatBase(cred, cfg.cnBase)}${VIDEO_GENERATIONS_PATH}`;
                const resp = await fetch(upstreamUrl, {
                    method: "POST",
                    headers: buildMediaHeaders(cred, cfg),
                    body: JSON.stringify(buildWorkBuddyVideoBody({ ...parsed, model: targetModelId, prompt }, matchedModel?.videoGeneration)),
                    signal: AbortSignal.timeout(cfg.videoTimeoutMs),
                });
                const text = await resp.text();
                if (!resp.ok) {
                    const info = classifyUpstreamError(resp.status, text);
                    writeOpenAIError(res, info.status, info.kind, `WorkBuddy 提交生视频失败：${info.hint}（${extractUpstreamErrorMessage(text)}）`);
                    return;
                }
                const envJson = JSON.parse(text);
                if (typeof envJson?.code === "number" && envJson.code !== 0) {
                    writeOpenAIError(res, 400, "upstream_rejected", `WorkBuddy 生视频被拒绝（code ${envJson.code}）：${extractUpstreamErrorMessage(text)}`);
                    return;
                }
                const taskId = nonEmpty(envJson?.data?.id);
                if (!taskId) {
                    writeOpenAIError(res, 502, "empty_result", "WorkBuddy 生视频接口未返回 task id");
                    return;
                }
                writeJson(res, 200, { id: taskId, model: targetModelId, status: "submitted" });
                return;
            }

            if (req.method === "POST" && pathname === "/v1/videos/tasks") {
                const rawBody = await readRequestBody(req);
                let parsed;
                try {
                    parsed = JSON.parse(rawBody);
                } catch {
                    writeOpenAIError(res, 400, "invalid_request_error", "请求体不是合法 JSON");
                    return;
                }
                const taskId = nonEmpty(parsed?.task_id) || nonEmpty(parsed?.id);
                if (!taskId) {
                    writeOpenAIError(res, 400, "invalid_request_error", "轮询视频任务缺少 task_id");
                    return;
                }
                const cred = await ensureWorkBuddyAvailable();
                const upstreamUrl = `${chatBase(cred, cfg.cnBase)}${VIDEO_TASKS_PATH}`;
                const resp = await fetch(upstreamUrl, {
                    method: "POST",
                    headers: buildMediaHeaders(cred, cfg),
                    body: JSON.stringify({ task_id: taskId }),
                    signal: AbortSignal.timeout(cfg.jsonTimeoutMs),
                });
                const text = await resp.text();
                if (!resp.ok) {
                    const info = classifyUpstreamError(resp.status, text);
                    writeOpenAIError(res, info.status, info.kind, `WorkBuddy 轮询视频任务失败：${info.hint}（${extractUpstreamErrorMessage(text)}）`);
                    return;
                }
                const envJson = JSON.parse(text);
                if (typeof envJson?.code === "number" && envJson.code !== 0) {
                    writeOpenAIError(res, 400, "upstream_rejected", `WorkBuddy 视频任务查询失败（code ${envJson.code}）：${extractUpstreamErrorMessage(text)}`);
                    return;
                }
                const data = envJson?.data && typeof envJson.data === "object" ? envJson.data : {};
                writeJson(res, 200, {
                    id: taskId,
                    status: nonEmpty(data.status) || "processing",
                    data: Array.isArray(data.data) ? data.data : [],
                    ...(data.usage ? { usage: data.usage } : {}),
                });
                return;
            }

            writeOpenAIError(res, 404, "not_found", `未找到路由: ${req.method} ${pathname}`);
        } catch (err) {
            if (!res.headersSent) {
                const status = err?.httpStatus || 500;
                const code = err?.code || "internal_error";
                writeOpenAIError(res, status, code, err?.message || String(err));
            } else if (!res.writableEnded) {
                res.end();
            }
        }
    });

    return {
        server,
        start: () =>
            new Promise((resolvePromise, rejectPromise) => {
                server.once("error", rejectPromise);
                server.listen(cfg.port, cfg.host, () => {
                    server.off("error", rejectPromise);
                    const addr = server.address();
                    const actualPort = typeof addr === "object" && addr ? addr.port : cfg.port;
                    resolvePromise({ host: cfg.host, port: actualPort, baseUrl: `http://${cfg.host}:${actualPort}` });
                });
            }),
        close: () =>
            new Promise((resolvePromise) => {
                server.close(() => resolvePromise());
                server.closeAllConnections?.();
            }),
    };
}

// ============================================================================
// 9. CLI 入口
// ============================================================================

const isDirectRun = process.argv[1] && resolve(process.argv[1]) === fileURLToPath(import.meta.url);
if (isDirectRun) {
    const cfg = loadBridgeConfig();
    const bridge = createWorkBuddyBridgeServer(cfg);
    bridge
        .start()
        .then(({ baseUrl }) => {
            console.log(`[workbuddy-bridge] listening on ${baseUrl}/v1 (region=${cfg.region}, requireRunning=${cfg.requireRunning}, auth=${cfg.proxyToken ? "bearer" : "loopback-only"})`);
        })
        .catch((err) => {
            console.error(`[workbuddy-bridge] 启动失败: ${err.message}`);
            process.exitCode = 1;
        });
}
