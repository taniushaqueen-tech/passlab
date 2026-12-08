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
    setText('ct-throttled', a.length ? a.crackTimes.throttled : '—');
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

    // variante îmbunătățite (cererea rulează separat, ca să nu încetinească rezultatul de mai sus)
    if (a.length === 0) $('imp-box').hidden = true;
    else loadImprovements(password, mine);
  } catch (e) {
    if (mine === requestId) setText('val-error', e.message);
  }
}

async function loadImprovements(password, mine) {
  try {
    const data = await api('/api/improve', { password });
    if (mine !== requestId) return;
    renderImprovements(data);
  } catch {
    if (mine === requestId) $('imp-box').hidden = true;
  }
}

function renderImprovements(data) {
  const list = $('imp-list');
  list.replaceChildren();
  if (!data.variants.length && !data.message) { $('imp-box').hidden = true; return; }

  setText('imp-note', data.message ||
    'Variante care păstrează baza parolei tale. Caracterele adăugate sau schimbate sunt evidențiate.');

  for (const v of data.variants) {
    const li = document.createElement('li');
    li.className = 'variant';

    const head = document.createElement('div');
    head.className = 'v-head';
    const name = document.createElement('strong');
    name.textContent = v.label;
    const badge = document.createElement('span');
    badge.className = 'badge';
    badge.dataset.score = v.score;
    badge.textContent = `${v.scoreLabel} · ${v.bits} biți`;
    head.append(name, badge);

    const pw = document.createElement('div');
    pw.className = 'mono pw';
    for (const part of v.parts) {
      const span = document.createElement('span');
      if (part.c) span.className = 'chg';
      span.textContent = part.t;                 // textContent: fără risc XSS
      pw.appendChild(span);
    }

    const changes = document.createElement('ul');
    changes.className = 'v-changes';
    for (const text of v.changes) {
      const item = document.createElement('li');
      item.textContent = text;
      changes.appendChild(item);
    }

    const actions = document.createElement('div');
    actions.className = 'actions';
    const copy = document.createElement('button');
    copy.type = 'button';
    copy.textContent = 'Copiază';
    copy.addEventListener('click', async () => {
      try {
        await navigator.clipboard.writeText(v.password);
        copy.textContent = 'Copiat ✓';
      } catch {
        copy.textContent = 'Copiază manual';
      }
      setTimeout(() => { copy.textContent = 'Copiază'; }, 1600);
    });
    const test = document.createElement('button');
    test.type = 'button';
    test.textContent = 'Validează varianta';
    test.addEventListener('click', () => {
      $('val-input').value = v.password;
      validateNow();
    });
    actions.append(copy, test);

    li.append(head, pw, changes, actions);
    list.appendChild(li);
  }
  $('imp-box').hidden = false;
}

// ---------------------------------------------------------------- 3. Hashing
$('hash-btn').addEventListener('click', async () => {
  setText('hash-error', '');
  try {
    const h = await api('/api/hash', { password: $('hash-input').value, algorithm: $('hash-alg').value });
    setText('hash-output', h.hash);
    setText('hash-info',
      `${h.algorithm} · ${h.params} · salt ${h.saltBytes} octeți · hash ${h.hashBytes} octeți · ${h.millis} ms`);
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
