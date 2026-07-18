import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { execFileSync } from 'node:child_process';

const codexHome = process.env.CODEX_HOME || path.join(os.homedir(), '.codex');
const authPath = path.join(codexHome, 'auth.json');
const usageUrl = 'https://chatgpt.com/backend-api/wham/usage';
const configuredDisplayUrl = process.env.AI_STATUS_DISPLAY_URL || '';
const displayMac = '88-56-a6-5c-f4-6c';

function displayUrls() {
  if (configuredDisplayUrl) return [configuredDisplayUrl];
  const urls = ['http://ai-status.local'];
  try {
    const arp = execFileSync('arp', ['-a'], { encoding: 'utf8', windowsHide: true });
    const match = arp.match(new RegExp('\\b(\\d{1,3}(?:\\.\\d{1,3}){3})\\s+' + displayMac, 'i'));
    if (match) urls.push(`http://${match[1]}`);
  } catch {}
  return [...new Set(urls)];
}

async function requestDisplay(pathname, options = {}) {
  let lastError;
  for (const baseUrl of displayUrls()) {
    try {
      return await fetch(`${baseUrl}${pathname}`, options);
    } catch (error) {
      lastError = error;
    }
  }
  throw lastError || new Error('display unavailable');
}

function stateForDevice(state) {
  if (state === 'WORKING') return 'RUN';
  if (state === 'READY') return 'IDLE';
  if (state === 'NEEDS YOU') return 'ASK';
  // A restarted display has no task state yet. Treat that absence as idle so
  // a healthy quota sync does not perpetuate an "offline" screen.
  if (state === 'OFFLINE') return 'IDLE';
  return state === 'ERROR' ? 'ERROR' : 'OFF';
}

function remaining(window) {
  if (typeof window?.used_percent !== 'number') return '?';
  return Math.max(0, Math.min(100, Math.round(100 - window.used_percent)));
}

function windowLabel(window) {
  const seconds = Number(window?.limit_window_seconds);
  if (!Number.isFinite(seconds) || seconds <= 0) return 'USE';
  const hours = seconds / 3600;
  if (hours < 24) return `${Math.round(hours)}H`.slice(0, 4);
  const days = seconds / 86400;
  if (days < 45) return `${Math.round(days)}D`.slice(0, 4);
  return `${Math.round(days / 30)}MO`.slice(0, 4);
}

function resetText(window) {
  if (!Number.isFinite(window?.reset_at)) return '';
  return new Date(window.reset_at * 1000).toLocaleTimeString('zh-CN', {
    hour: '2-digit', minute: '2-digit', hour12: false,
  });
}

async function poll() {
  // Read only the OAuth fields needed to authenticate the official usage call.
  const auth = JSON.parse(fs.readFileSync(authPath, 'utf8').replace(/^\uFEFF/, ''));
  const headers = {
    Authorization: `Bearer ${auth.tokens.access_token}`,
    Accept: 'application/json',
    'User-Agent': 'AI-Status-Epaper/1.0',
  };
  if (auth.tokens.account_id) {
    headers['X-Account-Id'] = auth.tokens.account_id;
    headers['ChatClaude-Account-Id'] = auth.tokens.account_id;
  }
  const response = await fetch(usageUrl, { headers, signal: AbortSignal.timeout(15000) });
  if (!response.ok) throw new Error(`usage HTTP ${response.status}`);
  const usage = await response.json();

  // Preserve task state from the device. This service owns only quota data.
  const currentResponse = await requestDisplay('/status', { signal: AbortSignal.timeout(8000) });
  const current = await currentResponse.json();
  const primaryWindow = usage.rate_limit?.primary_window;
  const secondaryWindow = usage.rate_limit?.secondary_window;
  const primaryLabel = windowLabel(primaryWindow);
  const secondaryLabel = secondaryWindow ? windowLabel(secondaryWindow) : 'CRD';
  const primaryReset = resetText(primaryWindow);
  const secondaryReset = resetText(secondaryWindow);
  const credits = usage.credits;
  const resetCredits = usage.rate_limit_reset_credits;
  const resetCount = Number.isFinite(resetCredits?.available_count)
    ? String(resetCredits.available_count)
    : '?';
  const creditBalance = credits?.has_credits ? String(credits.balance ?? '?') : '0';
  const plan = String(usage.plan_type || 'codex').toUpperCase().slice(0, 4);
  const detail = primaryReset ? `${plan} ${primaryLabel} reset` :
                 credits?.has_credits ? `CRD ${creditBalance}` : 'Codex usage updated';
  const body = {
    name: current.name || 'CODEX',
    quota: remaining(primaryWindow),
    weekly_quota: secondaryWindow ? remaining(secondaryWindow) : '?',
    quota_label: primaryLabel,
    weekly_quota_label: secondaryWindow ? secondaryLabel : 'RST',
    reset_count: resetCount,
    state: stateForDevice(current.state),
    detail,
    reset_5h: primaryReset,
    reset_weekly: secondaryReset,
    credits_balance: creditBalance,
  };
  const update = await requestDisplay('/status', {
    method: 'POST', headers: { 'content-type': 'application/json' },
    body: JSON.stringify(body), signal: AbortSignal.timeout(15000),
  });
  if (!update.ok) throw new Error(`display HTTP ${update.status}`);
}

function run() {
  poll().catch(() => {}); // Credentials and errors never leave this machine.
}

run();
setInterval(run, 60_000);
