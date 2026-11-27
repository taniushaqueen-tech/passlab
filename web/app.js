'use strict';

const $ = (id) => document.getElementById(id);

async function api(path, payload) {
  const res = await fetch(path, {
    method: 'POST',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify(payload),
  });
  let data;
  try { data = await res.json(); } catch { data = { error: 'Răspuns invalid de la server.' }; }
  if (!res.ok) throw new Error(data.error || 'Eroare necunoscută.');
  return data;
}

function setText(id, text) { $(id).textContent = text; }

// ---------------------------------------------------------------- 1. Generator
const lengthInput = $('gen-length');
lengthInput.addEventListener('input', () => setText('gen-length-out', lengthInput.value));

$('gen-btn').addEventListener('click', async () => {
  setText('gen-error', '');
  try {
    const r = await api('/api/generate', {
      length: Number(lengthInput.value),
      lower: $('gen-lower').checked,
      upper: $('gen-upper').checked,
      digits: $('gen-digits').checked,
      symbols: $('gen-symbols').checked,
      excludeAmbiguous: $('gen-ambiguous').checked,
    });
    setText('gen-result', r.password);
    setText('gen-info', `Alfabet: ${r.poolSize} caractere · entropie ≈ ${r.entropyBits} biți`);
    for (const id of ['gen-copy', 'gen-analyze', 'gen-hash']) $(id).disabled = false;
  } catch (e) {
    setText('gen-error', e.message);
  }
});

$('gen-copy').addEventListener('click', async () => {
  try {
    await navigator.clipboard.writeText($('gen-result').textContent);
    setText('gen-info', 'Parola a fost copiată.');
  } catch {
    setText('gen-error', 'Nu am putut copia automat. Selectează parola și copiaz-o manual.');
  }
});

$('gen-analyze').addEventListener('click', () => {
  $('val-input').value = $('gen-result').textContent;
  validateNow();
  $('validator').scrollIntoView({ behavior: 'smooth' });
});

$('gen-hash').addEventListener('click', () => {
  $('hash-input').value = $('gen-result').textContent;
  $('hashing').scrollIntoView({ behavior: 'smooth' });
});

// ---------------------------------------------------------------- 2. Validator
$('val-toggle').addEventListener('change', (e) => {
  $('val-input').type = e.target.checked ? 'text' : 'password';
});

let timer = null;
let requestId = 0;

$('val-input').addEventListener('input', () => {
  clearTimeout(timer);
  timer = setTimeout(validateNow, 250);
});

function renderList(ulId, items, className) {
  const ul = $(ulId);
  ul.replaceChildren();
  for (const item of items) {
    const li = document.createElement('li');
    li.textContent = item.text;
    if (className && item.ok) li.className = className;
    ul.appendChild(li);
  }
}

async function validateNow() {
  const password = $('val-input').value;
  const mine = ++requestId;
  setText('val-error', '');
  try {
    const a = await api('/api/validate', { password });
    if (mine !== requestId) return;  // a sosit un răspuns mai nou

    setText('val-label', a.label);
    const bar = $('meter-bar');
    bar.dataset.score = a.score;
    bar.style.width = password.length === 0 ? '0' : `${(a.score + 1) * 20}%`;

    setText('st-length', a.length ? `${a.length} caractere` : '—');
    setText('st-pool', a.poolSize ? `${a.poolSize} simboluri posibile` : '—');
    setText('st-pool-bits', a.length ? `${a.entropyPool} biți` : '—');
    setText('st-shannon', a.length ? `${a.entropyShannon} biți` : '—');
    setText('st-guess', a.length ? `${a.guessBits} biți (≈ 2^${Math.round(a.guessBits)} încercări)` : '—');
    setText('ct-online', a.length ? a.crackTimes.online : '—');
    setText('ct-slow', a.length ? a.crackTimes.slowHash : '—');
    setText('ct-fast', a.length ? a.crackTimes.fastHash : '—');

    renderList('val-criteria', a.criteria.map((c) => ({ text: c.label, ok: c.passed })), 'ok');
    renderList('val-suggestions',
      a.suggestions.length || !a.length
        ? a.suggestions.map((s) => ({ text: s }))
        : [{ text: 'Nicio recomandare – parola arată bine.' }]);

    const tbody = $('val-path');
    tbody.replaceChildren();
    for (const seg of a.path) {
      const tr = document.createElement('tr');
      const tdToken = document.createElement('td');
      tdToken.className = 'mono';
      tdToken.textContent = seg.token;           // textContent: fără risc XSS
      const tdDetail = document.createElement('td');
      tdDetail.textContent = seg.detail;
      const tdBits = document.createElement('td');
      tdBits.textContent = seg.bits;
      tr.append(tdToken, tdDetail, tdBits);
      tbody.appendChild(tr);
    }
  } catch (e) {
    if (mine === requestId) setText('val-error', e.message);
  }
}

// ---------------------------------------------------------------- 3. Hashing
$('hash-btn').addEventListener('click', async () => {
  setText('hash-error', '');
  try {
    const h = await api('/api/hash', { password: $('hash-input').value });
    setText('hash-output', h.hash);
    setText('hash-info',
      `${h.algorithm} · N=2^${h.logN}, r=${h.r}, p=${h.p} · salt ${h.saltBytes} octeți · hash ${h.hashBytes} octeți · ${h.millis} ms`);
    $('verify-hash').value = h.hash;
  } catch (e) {
    setText('hash-error', e.message);
  }
});

$('verify-btn').addEventListener('click', async () => {
  setText('verify-error', '');
  setText('verify-result', '');
  try {
    const r = await api('/api/verify', {
      password: $('verify-password').value,
      hash: $('verify-hash').value.trim(),
    });
    setText('verify-result', r.match ? '✓ Parola corespunde hash-ului.' : '✗ Parola NU corespunde hash-ului.');
  } catch (e) {
    setText('verify-error', e.message);
  }
});
