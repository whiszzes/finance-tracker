/* ═══════════════════════════════════════════
   财记 — 应用逻辑 v2
   ═══════════════════════════════════════════ */

// ─── State ───
const API = '';
let charts = {};
let currentPage = 1, recTotalPages = 1;
let activeBudgetTab = 'month';
let sidebarOpen = false;
let _recReqId = 0, _dashReqId = 0, _budgetReqId = 0, _statReqId = 0;
let currentUser = null;
let _qaCatsCache = {};
let _confirmResolve = null;

// Month/year state
let recMonth = '', statMonth = '', statYear = 0, budgetMonth = '', budgetYear = 0, dashMonth = '';

const fmtMonth = (y, m) => y + '-' + String(m).padStart(2, '0');
const nowYear = () => new Date().getFullYear();
const nowMonth = () => { const d = new Date(); return fmtMonth(d.getFullYear(), d.getMonth() + 1); };
const parseMonth = m => { const p = m.split('-'); return { y: +p[0], m: +p[1] }; };
const monthLabel = m => { const p = parseMonth(m); return p.y + '年' + p.m + '月'; };

// ─── Format Helpers ───
function fmt(n) {
  return '¥' + Number(n).toLocaleString('zh-CN', { minimumFractionDigits: 2, maximumFractionDigits: 2 });
}
function localDate(d) {
  const y = d.getFullYear(), mo = String(d.getMonth()+1).padStart(2,'0');
  const day = String(d.getDate()).padStart(2,'0'), h = String(d.getHours()).padStart(2,'0'), min = String(d.getMinutes()).padStart(2,'0');
  return `${y}-${mo}-${day}T${h}:${min}`;
}
const nowDate = () => localDate(new Date());
function escHtml(s) { const d = document.createElement('div'); d.textContent = s; return d.innerHTML; }
function escAttr(s) { return String(s).replace(/&/g,'&amp;').replace(/"/g,'&quot;').replace(/'/g,'&#39;').replace(/</g,'&lt;').replace(/>/g,'&gt;'); }

function catEmoji(name) {
  const map = {
    '餐饮':'🍜','外卖':'🍱','早餐':'🥐','午餐':'🍚','晚餐':'🍲','零食':'🍿',
    '交通':'🚗','打车':'🚕','公交':'🚌','地铁':'🚇','加油':'⛽','购物':'🛍️',
    '住房':'🏠','房租':'🏠','房贷':'🏠','水电':'💡','物业':'🏢',
    '通讯':'📱','娱乐':'🎮','游戏':'🎮','电影':'🎬','旅行':'✈️','健身':'🏋️',
    '医疗':'🏥','教育':'📚','人情':'🎁','红包':'🧧','服饰':'👔','美妆':'💄',
    '宠物':'🐱','日用':'🧴','其他支出':'📦',
    '工资':'💼','奖金':'🏆','兼职':'💪','投资收益':'📈','理财':'📈',
    '其他收入':'💰','退款':'↩️'
  };
  return map[name] || '📄';
}

function pctChange(cur, prev) {
  if (prev === 0) return cur > 0 ? '<span class="pct-change pct-positive">+∞</span>' : '<span class="pct-change">-</span>';
  const diff = (cur - prev) / prev * 100;
  const sign = diff >= 0 ? '+' : '';
  const cls = diff > 0 ? 'pct-positive' : diff < 0 ? 'pct-negative' : '';
  return `<span class="pct-change ${cls}">${sign}${diff.toFixed(1)}%</span>`;
}

// ─── Number Animation ───
function animateValue(el, end, duration = 600) {
  const start = parseFloat(el.dataset.animValue || '0');
  if (start === end) return;
  const startTime = performance.now();
  el.dataset.animValue = end;
  function update(t) {
    const p = Math.min((t - startTime) / duration, 1);
    const eased = 1 - Math.pow(1 - p, 3);
    el.textContent = fmt(start + (end - start) * eased);
    if (p < 1) requestAnimationFrame(update);
  }
  requestAnimationFrame(update);
}

// ─── Toast ───
function toast(msg, type = 'success') {
  const c = document.getElementById('toastContainer');
  const icons = { success: '✅', error: '❌', warning: '⚠️', info: 'ℹ️' };
  const el = document.createElement('div');
  el.className = `toast toast-${type}`;
  el.innerHTML = `<span>${icons[type] || 'ℹ️'}</span><span>${msg}</span>`;
  c.appendChild(el);
  setTimeout(() => {
    el.style.animation = 'toastOut .3s ease-in forwards';
    setTimeout(() => el.remove(), 300);
  }, 2500);
}

// ─── Theme ───
const STORAGE_THEME_KEY = 'finance_theme';
function getStoredTheme() {
  return localStorage.getItem(STORAGE_THEME_KEY) || 'light';
}
function setTheme(theme) {
  document.documentElement.setAttribute('data-theme', theme);
  localStorage.setItem(STORAGE_THEME_KEY, theme);
}
function toggleTheme() {
  const current = document.documentElement.getAttribute('data-theme') || 'light';
  const next = current === 'dark' ? 'light' : 'dark';
  setTheme(next);
  // Refresh charts on visible page
  setTimeout(() => {
    const activePage = document.querySelector('.page.active');
    if (!activePage) return;
    if (activePage.id === 'pageDashboard') loadDashboard();
    else if (activePage.id === 'pageStatistics') loadStatistics();
  }, 50);
}

// ─── Modal Helpers ───
function openModal(id) {
  document.getElementById(id).classList.add('show');
  document.body.style.overflow = 'hidden';
}
function closeModal(id) {
  document.getElementById(id).classList.remove('show');
  document.body.style.overflow = '';
}
document.querySelectorAll('.modal-overlay').forEach(m => {
  m.addEventListener('click', e => {
    if (e.target === m) closeModal(m.id);
  });
});

// ─── Confirm Dialog ───
function showConfirm(msg) {
  return new Promise(resolve => {
    document.getElementById('confirmTitle').textContent = msg;
    openModal('confirmModal');
    _confirmResolve = ok => { closeModal('confirmModal'); resolve(ok); };
  });
}
document.getElementById('confirmOkBtn').addEventListener('click', () => { if (_confirmResolve) _confirmResolve(true); });
document.getElementById('confirmCancelBtn').addEventListener('click', () => { if (_confirmResolve) _confirmResolve(false); });

// ─── Sidebar ───
function toggleSidebar() {
  sidebarOpen = !sidebarOpen;
  document.getElementById('sidebar').classList.toggle('open', sidebarOpen);
  document.getElementById('sidebarOverlay').classList.toggle('show', sidebarOpen);
}
function closeSidebar() {
  if (window.innerWidth <= 768) {
    sidebarOpen = false;
    document.getElementById('sidebar').classList.remove('open');
    document.getElementById('sidebarOverlay').classList.remove('show');
  }
}

// ─── Navigation ───
const pageTitles = {
  dashboard: '仪表盘',
  records: '流水记录',
  statistics: '统计报表',
  budget: '预算管理',
  categories: '分类管理'
};

document.querySelectorAll('.sidebar-nav a[data-page]').forEach(a => {
  a.addEventListener('click', e => {
    e.preventDefault();
    const page = a.dataset.page;
    document.querySelectorAll('.sidebar-nav a').forEach(x => x.classList.remove('active'));
    a.classList.add('active');
    document.querySelectorAll('.page').forEach(p => p.classList.remove('active'));
    const target = document.getElementById('page' + page.charAt(0).toUpperCase() + page.slice(1));
    target.classList.add('active');
    target.style.animation = 'none';
    requestAnimationFrame(() => { target.style.animation = ''; target.classList.add('page-enter'); });
    document.getElementById('navbarTitle').textContent = pageTitles[page] || '财记';
    closeSidebar();
    switch (page) {
      case 'dashboard': loadDashboard(); break;
      case 'records': loadRecords(); break;
      case 'statistics': loadStatistics(); break;
      case 'budget': if (activeBudgetTab === 'year') loadYearBudget(budgetYear); else loadBudget(); break;
      case 'categories': loadCategories(); break;
    }
  });
});

// ─── API Client ───
async function api(method, path, body) {
  const opts = { method, headers: { 'Content-Type': 'application/json' } };
  if (body) opts.body = JSON.stringify(body);
  const r = await fetch(API + path, opts);
  return r.json();
}

// ═══════════════════════════════════════════
//  AUTH
// ═══════════════════════════════════════════
async function checkAuth() {
  const saved = localStorage.getItem('finance_user');
  if (saved) {
    try {
      currentUser = JSON.parse(saved);
      const d = await api('GET', '/api/auth/check');
      if (d.ok && d.data && d.data.user_id === currentUser.user_id) {
        document.getElementById('welcomePage').style.display = 'none';
        document.getElementById('appContainer').style.display = '';
        setTheme(getStoredTheme());
        updateSidebarUser();
        initApp();
        return true;
      }
    } catch (e) {}
  }
  currentUser = null;
  localStorage.removeItem('finance_user');
  document.getElementById('welcomePage').style.display = '';
  document.getElementById('appContainer').style.display = 'none';
  return false;
}

function showWelcomeLogin() {
  document.getElementById('welcomePage').style.display = 'none';
  document.getElementById('authModal').classList.add('show');
  setAuthFields();
  showLoginMode();
  setTimeout(() => document.getElementById('authUsername').focus(), 300);
}
function showWelcomeRegister() {
  document.getElementById('welcomePage').style.display = 'none';
  document.getElementById('authModal').classList.add('show');
  setAuthFields();
  setTimeout(showRegisterMode, 50);
}
function setAuthFields() {
  document.getElementById('authUsername').value = '';
  document.getElementById('authPassword').value = '';
  document.getElementById('authError').style.display = 'none';
}

function showLoginMode() {
  document.getElementById('authLoginMode').style.display = '';
  document.getElementById('authRegisterMode').style.display = 'none';
  document.getElementById('authError').style.display = 'none';
  document.getElementById('authTabLogin').classList.add('active');
  document.getElementById('authTabRegister').classList.remove('active');
  document.getElementById('authModalTitle').textContent = '欢迎回来';
  document.getElementById('authModalSub').textContent = '登录以继续使用财记';
}
function showRegisterMode() {
  document.getElementById('authLoginMode').style.display = 'none';
  document.getElementById('authRegisterMode').style.display = '';
  document.getElementById('authError').style.display = 'none';
  document.getElementById('authTabLogin').classList.remove('active');
  document.getElementById('authTabRegister').classList.add('active');
  document.getElementById('authModalTitle').textContent = '创建账号';
  document.getElementById('authModalSub').textContent = '注册以开始管理财务';
}

function showAuthError(msg) {
  const el = document.getElementById('authError');
  el.textContent = msg;
  el.style.display = '';
}

async function handleLogin() {
  try {
    const username = document.getElementById('authUsername').value.trim();
    const password = document.getElementById('authPassword').value;
    if (!username) { showAuthError('请输入用户名'); return; }
    if (!password) { showAuthError('请输入密码'); return; }

    const btn = document.querySelector('#authLoginMode .btn');
    btn.disabled = true; btn.innerHTML = '⏳ 登录中...';
    const d = await api('POST', '/api/auth/login', { username, password });
    if (d.ok) {
      currentUser = d.data;
      localStorage.setItem('finance_user', JSON.stringify(currentUser));
      closeModal('authModal');
      document.getElementById('appContainer').style.display = '';
      updateSidebarUser();
      initApp();
    } else {
      showAuthError(d.error || '登录失败');
    }
    btn.disabled = false; btn.innerHTML = '登录';
  } catch (e) {
    showAuthError('网络错误: ' + e.message);
  }
}

async function handleRegister() {
  try {
    const username = document.getElementById('authUsername').value.trim();
    const password = document.getElementById('authPassword').value;
    if (!username) { showAuthError('请输入用户名'); return; }
    if (username.length < 2) { showAuthError('用户名至少2个字符'); return; }
    if (password.length < 3) { showAuthError('密码至少3个字符'); return; }

    const btn = document.querySelector('#authRegisterMode .btn');
    btn.disabled = true; btn.innerHTML = '⏳ 注册中...';
    const d = await api('POST', '/api/auth/register', { username, password });
    if (d.ok) {
      currentUser = d.data;
      localStorage.setItem('finance_user', JSON.stringify(currentUser));
      closeModal('authModal');
      document.getElementById('appContainer').style.display = '';
      updateSidebarUser();
      toast('注册成功，欢迎使用！');
      initApp();
    } else {
      showAuthError(d.error || '注册失败');
    }
    btn.disabled = false; btn.innerHTML = '注册';
  } catch (e) {
    showAuthError('网络错误: ' + e.message);
  }
}

async function handleLogout() {
  const ok = await showConfirm('确定退出登录？');
  if (!ok) return;
  currentUser = null;
  localStorage.removeItem('finance_user');
  document.getElementById('sidebarUserName').textContent = '未登录';
  document.getElementById('sidebarAvatar').textContent = '?';
  document.getElementById('appContainer').style.display = 'none';
  document.getElementById('welcomePage').style.display = '';
}

function updateSidebarUser() {
  if (currentUser) {
    const name = currentUser.username || '用户';
    document.getElementById('sidebarUserName').textContent = name;
    document.getElementById('sidebarAvatar').textContent = name.charAt(0).toUpperCase();
  }
}

// Enter key for auth
document.addEventListener('keydown', e => {
  if (e.key === 'Enter' && document.getElementById('authModal').classList.contains('show')) {
    e.preventDefault();
    const isRegister = document.getElementById('authRegisterMode').style.display !== 'none';
    if (isRegister) handleRegister(); else handleLogin();
  }
});

// ═══════════════════════════════════════════
//  QUICK ADD
// ═══════════════════════════════════════════
async function loadQuickCats() {
  try {
    const [d1, d2] = await Promise.all([
      api('GET', '/api/categories?type=2'),
      api('GET', '/api/categories?type=1')
    ]);
    const expenseCats = d1.ok ? d1.data : [];
    const incomeCats = d2.ok ? d2.data : [];
    _qaCatsCache['2'] = expenseCats;
    _qaCatsCache['1'] = incomeCats;
    renderQuickCats(expenseCats);
  } catch (e) {}
}

function renderQuickCats(cats) {
  const grid = document.getElementById('quickCatsGrid');
  if (!cats || cats.length === 0) {
    grid.innerHTML = '<div style="font-size:12px;color:var(--text-3);padding:4px 0">暂无分类，请先在分类管理中添加</div>';
    return;
  }
  grid.innerHTML = cats.map(c =>
    `<button class="quick-cat-btn" onclick="openQuickAdd(${c.id})">
      <span>${catEmoji(c.name)}</span> ${escHtml(c.name)}
    </button>`
  ).join('');
}

function qaSetType(type) {
  document.querySelectorAll('.qa-type-btn').forEach(b => {
    b.classList.toggle('active', parseInt(b.dataset.type) === type);
  });
  renderQaCategoryGrid(type);
}

function qaFillAmount(n) {
  document.getElementById('qaAmount').value = n;
  document.getElementById('qaAmount').focus();
}

function renderQaCategoryGrid(type) {
  const cats = _qaCatsCache[String(type)] || [];
  const grid = document.getElementById('qaCatsGrid');
  const selectedId = parseInt(document.getElementById('qaCatId').value);
  grid.innerHTML = cats.map(c =>
    `<div class="qa-cat-option ${c.id === selectedId ? 'selected' : ''}" onclick="qaSelectCategory(${c.id}, this)">
      <span style="font-size:20px">${catEmoji(c.name)}</span>
      ${escHtml(c.name)}
    </div>`
  ).join('');
}

function qaSelectCategory(id, el) {
  document.getElementById('qaCatId').value = id;
  document.querySelectorAll('#qaCatsGrid .qa-cat-option').forEach(e => e.classList.remove('selected'));
  if (el) el.classList.add('selected');
}

async function openQuickAdd(catId) {
  document.getElementById('qaCatId').value = catId || '';
  document.getElementById('qaAmount').value = '';
  document.getElementById('qaRemark').value = '';
  qaSetType(2);
  renderQaCategoryGrid(2);
  openModal('quickAddModal');
  setTimeout(() => document.getElementById('qaAmount').focus(), 200);
}

async function submitQuickAdd() {
  try {
    const catId = parseInt(document.getElementById('qaCatId').value);
    const amount = parseFloat(document.getElementById('qaAmount').value);
    const remark = document.getElementById('qaRemark').value.trim();
    const activeBtn = document.querySelector('.qa-type-btn.active');
    const type = activeBtn ? parseInt(activeBtn.dataset.type) : 2;

    if (!amount || amount <= 0) { toast('请输入有效金额', 'error'); return; }
    if (!catId) { toast('请选择分类', 'error'); return; }

    const body = {
      type, category_id: catId, amount,
      record_time: nowDate().replace('T', ' ') + ':00',
      remark, pay_way: ''
    };
    const d = await api('POST', '/api/record', body);
    if (d.ok) {
      if (d.data && d.data.alert) toast(d.data.alert, 'warning');
      toast('记录已添加');
      closeModal('quickAddModal');
      loadDashboard();
      if (document.getElementById('pageRecords').classList.contains('active')) loadRecords();
    } else {
      toast(d.error || '保存失败', 'error');
    }
  } catch (e) {
    toast('保存失败: ' + e.message, 'error');
  }
}

// ═══════════════════════════════════════════
//  DASHBOARD
// ═══════════════════════════════════════════
async function loadDashboard() {
  try {
    const reqId = ++_dashReqId;
    if (!dashMonth) {
      // Probe current month, fall back to last month if empty
      const p = await api('GET', '/api/dashboard?month=' + nowMonth());
      dashMonth = (p.ok && p.data && p.data.total_expense === 0 && p.data.total_income === 0 && p.data.last_month)
        ? p.data.last_month : nowMonth();
    }
    const d = await api('GET', '/api/dashboard?month=' + dashMonth);
    if (!d.ok || reqId !== _dashReqId) return;
    const data = d.data;
    loadQuickCats();

    document.getElementById('dashMonth').textContent = monthLabel(dashMonth);
    animateValue(document.getElementById('dashIncome'), data.total_income);
    animateValue(document.getElementById('dashExpense'), data.total_expense);
    const bal = document.getElementById('dashBalance');
    animateValue(bal, data.balance);
    bal.style.color = data.balance >= 0 ? 'var(--success)' : 'var(--danger)';

    // Sidebar book name
    if (data.current_book_name) document.getElementById('sidebarBookName').textContent = data.current_book_name;

    // Recent records
    const tb = document.getElementById('dashRecords');
    tb.innerHTML = data.recent_records.map(r => `<tr style="cursor:pointer" onclick="editRecord(${r.id})">
      <td style="width:36px;font-size:18px;text-align:center;padding:8px 4px">${catEmoji(r.category_name)}</td>
      <td style="padding:8px 6px">
        <div style="font-weight:600;font-size:13px">${escHtml(r.category_name)}</div>
        <div style="font-size:11px;color:var(--text-3);margin-top:1px">${r.record_time.slice(0,10)}</div>
      </td>
      <td style="text-align:right;padding:8px 6px;white-space:nowrap">
        <div style="font-weight:700;font-size:14px;${r.type===1?'color:var(--success)':'color:var(--danger)'}">${r.type===1?'+':'-'}${fmt(r.amount).slice(1)}</div>
        <div style="font-size:11px;color:var(--text-3);margin-top:1px"><span class="badge ${r.type===1?'badge-income':'badge-expense'}" style="font-size:10px;padding:1px 6px">${r.type===1?'收入':'支出'}</span></div>
      </td>
    </tr>`).join('');

    // Top expenses
    const te = document.getElementById('dashTopExpenses');
    if (data.top_expenses && data.top_expenses.length > 0) {
      const rankClasses = ['gold', 'silver', 'bronze'];
      te.innerHTML = data.top_expenses.map((x, i) =>
        `<div class="top-expense-item">
          <div class="flex items-center gap-2">
            <span class="top-expense-rank ${rankClasses[i]||''}">${i+1}</span>
            <span>${escHtml(x.name)}</span>
          </div>
          <span style="font-weight:600;color:var(--danger)">${fmt(x.amount)}</span>
        </div>`
      ).join('');
    } else {
      te.innerHTML = '<div class="empty-state" style="padding:24px"><div class="empty-state-icon" style="font-size:24px">🎯</div><p>暂无支出数据，继续保持！</p></div>';
    }

    // Budget progress
    if (data.budget_total > 0) {
      const pct = data.budget_used_pct;
      document.getElementById('dashBudgetText').textContent = fmt(data.budget_spent) + ' / ' + fmt(data.budget_total);
      document.getElementById('dashBudgetBar').style.width = Math.min(pct, 100) + '%';
      document.getElementById('dashBudgetBar').className = 'progress-fill ' + (pct > 100 ? 'progress-red' : pct > 80 ? 'progress-yellow' : 'progress-green');
      document.getElementById('dashBudgetPct').textContent = pct.toFixed(1) + '%';
      document.getElementById('dashBudgetRemain').textContent = data.budget_remaining >= 0 ? '剩余 ' + fmt(data.budget_remaining) : '超支 ' + fmt(Math.abs(data.budget_remaining));
      document.getElementById('dashBudgetCard').style.display = '';
    } else {
      document.getElementById('dashBudgetCard').style.display = 'none';
    }

    // Comparison
    if (data.last_income > 0 || data.last_expense > 0) {
      document.getElementById('dashCmpMonth').textContent = 'vs ' + data.last_month;
      const ci = document.getElementById('dashCmpIncome');
      ci.textContent = fmt(data.last_income); ci.style.color = 'var(--success)';
      const ce = document.getElementById('dashCmpExpense');
      ce.textContent = fmt(data.last_expense); ce.style.color = 'var(--danger)';
      document.getElementById('dashCmpIncomePct').innerHTML = pctChange(data.total_income, data.last_income);
      document.getElementById('dashCmpExpensePct').innerHTML = pctChange(data.total_expense, data.last_expense);
      document.getElementById('dashCompareCard').style.display = '';
    } else {
      document.getElementById('dashCompareCard').style.display = 'none';
    }

    renderPieChart('expenseChart', data.expense_breakdown, ['#ef4444','#f97316','#eab308','#22c55e','#06b6d4','#8b5cf6','#ec4899']);
    renderPieChart('incomeChart', data.income_breakdown, ['#22c55e','#16a34a','#06b6d4','#8b5cf6','#3b82f6','#6366f1']);
    renderLineChart('dailyTrendChart', data.daily_expense);
  } catch (e) {
    toast('加载仪表盘失败', 'error');
  }
}

// ═══════════════════════════════════════════
//  RECORDS
// ═══════════════════════════════════════════
async function loadRecords() {
  try {
    const reqId = ++_recReqId;
    if (!recMonth) { recMonth = nowMonth(); document.getElementById('recMonthLabel').textContent = monthLabel(recMonth); }
    const type = document.getElementById('recType').value;
    const d = await api('GET', `/api/records?month=${recMonth}&type=${type}&page=${currentPage}`);
    if (!d.ok || reqId !== _recReqId) return;
    const data = d.data;

    const tb = document.getElementById('recTbody');
    const empty = document.getElementById('recEmpty');

    if (data.records.length === 0) {
      tb.innerHTML = '';
      empty.style.display = 'flex';
    } else {
      empty.style.display = 'none';
      tb.innerHTML = data.records.map(r => `<tr style="cursor:pointer" onclick="editRecord(${r.id})">
        <td style="width:36px;font-size:20px;text-align:center;padding:10px 6px">${catEmoji(r.category_name)}</td>
        <td style="padding:10px 8px">
          <div style="font-weight:600;font-size:13px">${escHtml(r.category_name)}</div>
          <div style="font-size:11px;color:var(--text-3);margin-top:2px">${r.record_time.slice(0,16)}${r.pay_way ? ' · '+escHtml(r.pay_way) : ''}</div>
        </td>
        <td style="text-align:right;padding:10px 8px;white-space:nowrap">
          <div style="font-weight:700;font-size:14px;${r.type===1?'color:var(--success)':'color:var(--danger)'}">${r.type===1?'+':'-'}${fmt(r.amount).slice(1)}</div>
          <div style="font-size:11px;color:var(--text-3);margin-top:2px;display:flex;align-items:center;gap:4px;justify-content:flex-end">
            <span class="badge ${r.type===1?'badge-income':'badge-expense'}" style="font-size:10px;padding:1px 6px">${r.type===1?'收入':'支出'}</span>
            ${r.remark ? '<span>· '+escHtml(r.remark)+'</span>' : ''}
            <span onclick="event.stopPropagation();deleteRecord(${r.id})" style="cursor:pointer;color:var(--danger);opacity:.5;font-size:13px;margin-left:4px" title="删除">🗑️</span>
          </div>
        </td>
      </tr>`).join('');
    }

    recTotalPages = data.total_pages;
    document.getElementById('recInfo').textContent = `共 ${data.total} 条记录`;
    document.getElementById('recPage').textContent = `第 ${data.page} / ${data.total_pages} 页`;
    document.getElementById('recPrev').style.display = data.page > 1 ? 'inline-flex' : 'none';
    document.getElementById('recNext').style.display = data.page < data.total_pages ? 'inline-flex' : 'none';
  } catch (e) {
    toast('加载流水记录失败', 'error');
  }
}

function changePage(delta) {
  currentPage += delta;
  if (currentPage < 1) currentPage = 1;
  if (currentPage > recTotalPages) currentPage = recTotalPages;
  loadRecords();
}

async function openAddRecord() {
  document.getElementById('recordModalTitle').textContent = '添加记录';
  document.getElementById('recEditId').value = '';
  document.getElementById('recFormType').value = '2';
  document.getElementById('recFormAmount').value = '';
  document.getElementById('recFormTime').value = nowDate();
  document.getElementById('recFormRemark').value = '';
  document.getElementById('recFormPayway').value = '';
  await updateCategorySelect();
  openModal('recordModal');
}

async function editRecord(id) {
  document.getElementById('recordModalTitle').textContent = '编辑记录';
  document.getElementById('recEditId').value = id;
  const d = await api('GET', `/api/record/${id}`);
  if (!d.ok) return;
  const r = d.data;
  document.getElementById('recFormType').value = r.type;
  await updateCategorySelect();
  document.getElementById('recFormCategory').value = r.category_id;
  document.getElementById('recFormAmount').value = r.amount;
  document.getElementById('recFormTime').value = r.record_time.slice(0, 16);
  document.getElementById('recFormRemark').value = r.remark;
  document.getElementById('recFormPayway').value = r.pay_way;
  openModal('recordModal');
}

async function submitRecord() {
  try {
    const editId = document.getElementById('recEditId').value;
    const body = {
      type: parseInt(document.getElementById('recFormType').value),
      category_id: parseInt(document.getElementById('recFormCategory').value),
      amount: parseFloat(document.getElementById('recFormAmount').value),
      record_time: document.getElementById('recFormTime').value.replace('T', ' ') + ':00',
      remark: document.getElementById('recFormRemark').value,
      pay_way: document.getElementById('recFormPayway').value
    };
    if (!body.amount || body.amount <= 0) { toast('请输入有效金额', 'error'); return; }
    if (!body.category_id) { toast('请选择分类', 'error'); return; }

    let d;
    if (editId) d = await api('PUT', '/api/record/' + editId, body);
    else d = await api('POST', '/api/record', body);
    if (d.ok) {
      if (d.data && d.data.alert) toast(d.data.alert, 'warning');
      toast(editId ? '记录已更新' : '记录已添加');
      closeModal('recordModal');
      loadRecords();
      if (currentPage === 1) loadDashboard();
    } else toast(d.error || '操作失败', 'error');
  } catch (e) {
    toast('操作失败: ' + e.message, 'error');
  }
}

async function deleteRecord(id) {
  try {
    const ok = await showConfirm('确定删除这条记录？');
    if (!ok) return;
    const d = await api('DELETE', '/api/record/' + id);
    if (d.ok) {
      toast('记录已删除');
      await loadRecords();
      if (currentPage > recTotalPages) { currentPage = recTotalPages; await loadRecords(); }
      loadDashboard();
    } else toast(d.error || '删除失败', 'error');
  } catch (e) {
    toast('删除失败: ' + e.message, 'error');
  }
}

async function updateCategorySelect() {
  const type = document.getElementById('recFormType').value;
  const d = await api('GET', `/api/categories?type=${type}`);
  if (!d.ok) return;
  document.getElementById('recFormCategory').innerHTML = d.data.map(c => `<option value="${c.id}">${escHtml(c.name)}</option>`).join('');
}

function exportCSV() {
  const month = recMonth || nowMonth();
  const a = document.createElement('a');
  a.href = '/api/csv-export?month=' + month;
  a.download = month + '_export.csv';
  document.body.appendChild(a);
  a.click();
  a.remove();
  toast('正在下载 ' + month + ' 的账单');
}

function changeDashMonth(delta) {
  const p = parseMonth(dashMonth);
  p.m += delta;
  if (p.m < 1) { p.m = 12; p.y--; }
  if (p.m > 12) { p.m = 1; p.y++; }
  dashMonth = fmtMonth(p.y, p.m);
  loadDashboard();
}

function changeRecMonth(delta) {
  const p = parseMonth(recMonth);
  p.m += delta;
  if (p.m < 1) { p.m = 12; p.y--; }
  if (p.m > 12) { p.m = 1; p.y++; }
  recMonth = fmtMonth(p.y, p.m);
  document.getElementById('recMonthLabel').textContent = monthLabel(recMonth);
  currentPage = 1;
  loadRecords();
}

// ═══════════════════════════════════════════
//  CATEGORIES
// ═══════════════════════════════════════════
async function loadCategories() {
  try {
    const [d1, d2] = await Promise.all([
      api('GET', '/api/categories?type=1'),
      api('GET', '/api/categories?type=2')
    ]);
    renderCategoryList('catIncomeList', d1.ok ? d1.data : []);
    renderCategoryList('catExpenseList', d2.ok ? d2.data : []);
  } catch (e) {
    toast('加载分类失败', 'error');
  }
}

function renderCategoryList(id, cats) {
  const el = document.getElementById(id);
  if (cats.length === 0) {
    el.innerHTML = '<div class="empty-state" style="padding:24px"><div class="empty-state-icon">🏷️</div><p>还没有分类，点击右上角添加吧</p></div>';
    return;
  }
  el.innerHTML = cats.map(c => `<div class="cat-item">
    <span style="font-weight:500;font-size:13px">${catEmoji(c.name)} ${escHtml(c.name)}</span>
    <div class="flex gap-1">
      <button class="btn btn-sm btn-ghost" onclick="openRenameCategory(${c.id},'${escAttr(c.name)}')" title="重命名">✏️</button>
      <button class="btn btn-sm btn-ghost" onclick="deleteCat(${c.id},'${escAttr(c.name)}')" title="删除" style="color:var(--danger)">✕</button>
    </div>
  </div>`).join('');
}

async function deleteCat(id, name) {
  const ok = await showConfirm(`确定删除分类"${name}"？`);
  if (!ok) return;
  const d = await api('DELETE', `/api/category/${id}`);
  if (d.ok) { toast('分类已删除'); loadCategories(); }
  else toast(d.error || '删除失败', 'error');
}

function openAddCategory() {
  document.getElementById('catFormName').value = '';
  openModal('categoryModal');
}

async function submitCategory() {
  const name = document.getElementById('catFormName').value.trim();
  const type = parseInt(document.getElementById('catFormType').value);
  if (!name) { toast('请输入分类名称', 'error'); return; }
  const d = await api('POST', '/api/category', { name, type });
  if (d.ok) { toast('分类已添加'); closeModal('categoryModal'); loadCategories(); }
  else toast(d.error || '添加失败', 'error');
}

function openRenameCategory(id, name) {
  document.getElementById('renameCatId').value = id;
  document.getElementById('renameCatName').value = name;
  openModal('renameCatModal');
}

async function submitRenameCategory() {
  const id = document.getElementById('renameCatId').value;
  const name = document.getElementById('renameCatName').value.trim();
  if (!name) { toast('请输入分类名称', 'error'); return; }
  const d = await api('PUT', '/api/category/' + id, { name });
  if (d.ok) { toast('分类已重命名'); closeModal('renameCatModal'); loadCategories(); }
  else toast(d.error || '重命名失败', 'error');
}

// ═══════════════════════════════════════════
//  STATISTICS
// ═══════════════════════════════════════════
function switchStatView() {
  try {
    const v = document.getElementById('statType').value;
    const isNormal = v !== 'compare';
    document.getElementById('statMonthNav').style.display = isNormal && v === 'month' ? '' : 'none';
    document.getElementById('statYearNav').style.display = isNormal && v === 'year' ? '' : 'none';
    document.getElementById('monthCharts').style.display = isNormal && v === 'month' ? '' : 'none';
    document.getElementById('yearlyChartWrap').style.display = isNormal && v === 'year' ? '' : 'none';
    document.getElementById('compareControls').style.display = v === 'compare' ? '' : 'none';
    document.getElementById('compareResult').style.display = 'none';

    if (v === 'compare') {
      const p = parseMonth(statMonth);
      document.getElementById('cmpMonth1').value = statMonth;
      document.getElementById('cmpMonth2').value = fmtMonth(p.m===1?p.y-1:p.y, p.m===1?12:p.m-1);
      document.getElementById('cmpYear1').value = statYear || nowYear();
      document.getElementById('cmpYear2').value = (statYear || nowYear()) - 1;
      setTimeout(() => loadMonthCompare(), 100);
    } else if (v === 'month') {
      loadMonthStats(statMonth);
    } else {
      loadYearStats(statYear || nowYear());
    }
  } catch (e) {
    toast('切换视图失败', 'error');
  }
}

async function loadStatistics() {
  try {
    const v = document.getElementById('statType').value;
    if (v === 'month') loadMonthStats(statMonth);
    else loadYearStats(statYear || nowYear());
  } catch (e) {
    toast('加载统计数据失败', 'error');
  }
}

async function loadMonthStats(month) {
  try {
    const reqId = ++_statReqId;
    const d = await api('GET', '/api/statistics/month?month=' + month);
    if (!d.ok || reqId !== _statReqId) return;
    const data = d.data;
    animateValue(document.getElementById('statIncome'), data.total_income);
    animateValue(document.getElementById('statExpense'), data.total_expense);
    const bal = document.getElementById('statBalance');
    bal.textContent = fmt(data.balance);
    bal.style.color = data.balance >= 0 ? 'var(--primary)' : 'var(--danger)';
    renderPieChart('statExpenseChart', data.expense_by_category, ['#ef4444','#f97316','#eab308','#22c55e','#06b6d4','#8b5cf6','#ec4899']);
    renderPieChart('statIncomeChart', data.income_by_category, ['#22c55e','#16a34a','#06b6d4','#8b5cf6','#3b82f6','#6366f1']);
    renderBarChart('dailyChart', data.daily_expense, '每日支出');
  } catch (e) {
    toast('加载统计数据失败', 'error');
  }
}

async function loadYearStats(year) {
  try {
    const reqId = ++_statReqId;
    const d = await api('GET', `/api/statistics/year?year=${year}`);
    if (!d.ok || reqId !== _statReqId) return;
    const data = d.data;
    document.getElementById('statIncome').textContent = '-';
    document.getElementById('statExpense').textContent = fmt(data.total_expense);
    document.getElementById('statBalance').textContent = '-';
    renderBarChart('yearlyChart', data.monthly_expense, '月度支出');
    ['statExpenseChart','statIncomeChart','dailyChart'].forEach(id => {
      if (charts[id]) { charts[id].destroy(); delete charts[id]; }
    });
  } catch (e) {
    toast('加载统计数据失败', 'error');
  }
}

async function loadMonthCompare() {
  try {
    const m1 = document.getElementById('cmpMonth1').value;
    const m2 = document.getElementById('cmpMonth2').value;
    if (!m1 || !m2) { toast('请选择两个月份', 'error'); return; }
    const d = await api('GET', `/api/statistics/compare/month?month1=${m1}&month2=${m2}`);
    if (!d.ok) return;
    const data = d.data;

    document.getElementById('compareResult').innerHTML = `
      <div class="flex justify-between items-center mb-3">
        <span class="card-title">月对比: ${m1} vs ${m2}</span>
      </div>
      <table class="compare-table w-full">
        <thead><tr><th>项目</th><th style="text-align:right">${m1}</th><th style="text-align:right">${m2}</th><th style="text-align:right">变化</th></tr></thead>
        <tbody>
          <tr><td style="font-weight:500;color:var(--success)">收入</td>
            <td style="text-align:right;font-weight:600">${fmt(data.income1)}</td>
            <td style="text-align:right;font-weight:600">${fmt(data.income2)}</td>
            <td style="text-align:right">${pctChange(data.income1, data.income2)}</td></tr>
          <tr><td style="font-weight:500;color:var(--danger)">支出</td>
            <td style="text-align:right;font-weight:600">${fmt(data.expense1)}</td>
            <td style="text-align:right;font-weight:600">${fmt(data.expense2)}</td>
            <td style="text-align:right">${pctChange(data.expense1, data.expense2)}</td></tr>
          <tr><td style="font-weight:500">结余</td>
            <td style="text-align:right;font-weight:600">${fmt(data.balance1)}</td>
            <td style="text-align:right;font-weight:600">${fmt(data.balance2)}</td>
            <td style="text-align:right">-</td></tr>
        </tbody>
      </table>
      ${data.top_expenses && data.top_expenses.length > 0 ? `
        <div style="font-weight:600;font-size:13px;margin-top:16px;margin-bottom:6px">${m1} 支出 Top5</div>
        ${data.top_expenses.map(x => `<div class="flex justify-between py-1 text-sm"><span>${escHtml(x.name)}</span><span style="font-weight:600;color:var(--danger)">${fmt(x.amount)}</span></div>`).join('')}
      ` : ''}
    `;
    document.getElementById('compareResult').style.display = '';
  } catch (e) {
    toast('加载对比数据失败', 'error');
  }
}

async function loadYearCompare() {
  try {
    const y1 = parseInt(document.getElementById('cmpYear1').value);
    const y2 = parseInt(document.getElementById('cmpYear2').value);
    if (!y1 || !y2) { toast('请输入两个年份', 'error'); return; }
    const d = await api('GET', `/api/statistics/compare/year?year1=${y1}&year2=${y2}`);
    if (!d.ok) return;
    const data = d.data;

    document.getElementById('compareResult').innerHTML = `
      <div class="flex justify-between items-center mb-3">
        <span class="card-title">年对比: ${y1} vs ${y2}</span>
      </div>
      <table class="compare-table w-full">
        <thead><tr><th>项目</th><th style="text-align:right">${y1}</th><th style="text-align:right">${y2}</th><th style="text-align:right">变化</th></tr></thead>
        <tbody>
          <tr><td style="font-weight:500;color:var(--success)">收入</td>
            <td style="text-align:right;font-weight:600">${fmt(data.income1)}</td>
            <td style="text-align:right;font-weight:600">${fmt(data.income2)}</td>
            <td style="text-align:right">${pctChange(data.income1, data.income2)}</td></tr>
          <tr><td style="font-weight:500;color:var(--danger)">支出</td>
            <td style="text-align:right;font-weight:600">${fmt(data.expense1)}</td>
            <td style="text-align:right;font-weight:600">${fmt(data.expense2)}</td>
            <td style="text-align:right">${pctChange(data.expense1, data.expense2)}</td></tr>
          <tr><td style="font-weight:500">结余</td>
            <td style="text-align:right;font-weight:600">${fmt(data.balance1)}</td>
            <td style="text-align:right;font-weight:600">${fmt(data.balance2)}</td>
            <td style="text-align:right">-</td></tr>
        </tbody>
      </table>`;
    document.getElementById('compareResult').style.display = '';
  } catch (e) {
    toast('加载对比数据失败', 'error');
  }
}

function changeStatMonth(delta) {
  const p = parseMonth(statMonth);
  p.m += delta;
  if (p.m < 1) { p.m = 12; p.y--; }
  if (p.m > 12) { p.m = 1; p.y++; }
  statMonth = fmtMonth(p.y, p.m);
  document.getElementById('statMonthLabel').textContent = monthLabel(statMonth);
  loadStatistics();
}
function changeStatYear(delta) {
  statYear += delta;
  document.getElementById('statYearLabel').textContent = statYear + '年';
  loadStatistics();
}

// ═══════════════════════════════════════════
//  BUDGET
// ═══════════════════════════════════════════
async function loadBudget() {
  try {
    const reqId = ++_budgetReqId;
    const month = budgetMonth || nowMonth();
    document.getElementById('budgetMonthLabel').textContent = monthLabel(month);
    const d = await api('GET', `/api/budget/month?month=${month}`);
    if (!d.ok || reqId !== _budgetReqId) return;
    const data = d.data;
    const container = document.getElementById('budgetCards');

    // Budget summary
    const summaryCard = document.getElementById('budgetSummaryCard');
    const budgets = data.budgets || [];
    if (budgets.length === 0) {
      summaryCard.style.display = 'none';
      container.innerHTML = '<div class="col-span-full empty-state"><div class="empty-state-icon">🎯</div><p>还没有设置预算，点击右上角开始规划吧</p></div>';
      return;
    }
    const totalBudget = budgets.reduce((s, b) => s + b.amount, 0);
    const totalSpent = budgets.reduce((s, b) => s + b.spent, 0);
    const pct = totalBudget > 0 ? Math.min(100, (totalSpent / totalBudget * 100)) : 0;
    const sumColor = pct > 100 ? 'progress-red' : pct > 80 ? 'progress-yellow' : 'progress-green';
    const remaining = totalBudget - totalSpent;
    document.getElementById('budgetSummary').innerHTML = `
      <div class="budget-summary-item"><div class="label">总预算</div><div class="value primary">${fmt(totalBudget)}</div></div>
      <div class="budget-summary-item"><div class="label">已支出</div><div class="value expense">${fmt(totalSpent)}</div></div>
      <div class="budget-summary-item"><div class="label">${remaining >= 0 ? '剩余' : '超支'}</div><div class="value ${remaining >= 0 ? 'income' : 'expense'}">${fmt(Math.abs(remaining))}</div></div>
    `;
    document.getElementById('budgetSummarySpentLabel').textContent = `已支出 ${fmt(totalSpent)} / ${fmt(totalBudget)}`;
    document.getElementById('budgetSummaryPct').textContent = pct.toFixed(0) + '%';
    document.getElementById('budgetSummaryBar').style.width = pct + '%';
    document.getElementById('budgetSummaryBar').className = 'progress-fill ' + sumColor;
    summaryCard.style.display = '';

    const mp = parseMonth(month);
    const now = new Date();
    const isPastMonth = mp.y < now.getFullYear() || (mp.y === now.getFullYear() && mp.m < now.getMonth() + 1);
    const isFutureMonth = mp.y > now.getFullYear() || (mp.y === now.getFullYear() && mp.m > now.getMonth() + 1);
    const daysInMonth = new Date(mp.y, mp.m, 0).getDate();
    const daysElapsed = isFutureMonth ? 0 : isPastMonth ? daysInMonth : now.getDate();

    container.innerHTML = budgets.map(b => {
      const cardPct = b.amount > 0 ? Math.min(100, (b.spent / b.amount * 100)) : 0;
      const cardColor = cardPct > 100 ? 'progress-red' : cardPct > 80 ? 'progress-yellow' : 'progress-green';
      const dailyAvg = daysElapsed > 0 ? b.spent / daysElapsed : 0;
      const projected = dailyAvg * daysInMonth;
      const overBudget = b.remaining < 0;
      return `<div class="card budget-card" onclick="editBudget(${b.category_id})">
        <div class="budget-card-header">
          <span class="budget-card-cat">${escHtml(b.category_name)}</span>
          <div class="budget-card-actions">
            <button class="btn btn-sm btn-ghost" onclick="event.stopPropagation();deleteBudget('${escAttr(month)}',${b.category_id})" style="color:var(--text-3);padding:4px 6px" title="删除">✕</button>
          </div>
        </div>
        <div class="budget-card-numbers">
          <span>已用 ${fmt(b.spent)}</span>
          <span>预算 ${fmt(b.amount)}</span>
        </div>
        <div class="progress-bar"><div class="progress-fill ${cardColor}" style="width:${cardPct}%"></div></div>
        <div class="budget-card-footer">
          <span style="font-weight:500;color:${overBudget ? 'var(--danger)' : 'var(--text-3)'}">${overBudget ? `超支 ${fmt(Math.abs(b.remaining))}` : `剩余 ${fmt(b.remaining)}`}</span>
          ${!isFutureMonth ? `<span>日均 ${fmt(dailyAvg)}</span>` : ''}
        </div>
        ${b.amount > 0 && projected > b.amount && !isFutureMonth ? `<div style="margin-top:4px;font-size:10px;color:var(--danger)">预计超支 ${fmt(projected - b.amount)}</div>` : ''}
      </div>`;
    }).join('');
  } catch (e) {
    toast('加载预算失败', 'error');
  }
}

async function editBudget(catId) {
  try {
    const month = budgetMonth || nowMonth();
    const d = await api('GET', `/api/budget/month?month=${month}`);
    if (!d.ok) return;
    const budget = (d.data.budgets || []).find(b => b.category_id === catId);
    if (!budget) return;
    document.getElementById('budgetModalTitle').textContent = '编辑月度预算';
    document.getElementById('budgetFormMonth').value = month;
    document.getElementById('budgetFormAmount').value = budget.amount;
    document.getElementById('budgetFormCategory').value = catId;
    const catD = await api('GET', '/api/categories?type=2');
    if (catD.ok) {
      document.getElementById('budgetFormCategory').innerHTML = '<option value="0">全部</option>' + catD.data.map(c => `<option value="${c.id}">${escHtml(c.name)}</option>`).join('');
      document.getElementById('budgetFormCategory').value = catId;
    }
    window._editingBudgetCategory = catId;
    openModal('budgetModal');
  } catch (e) {
    toast('加载预算信息失败', 'error');
  }
}

async function deleteBudget(month, catId) {
  const ok = await showConfirm('确定删除此预算？');
  if (!ok) return;
  const d = await api('POST', '/api/budget/month/delete', { month, category_id: catId });
  if (d.ok) { toast('预算已删除'); loadBudget(); }
  else toast(d.error || '删除失败', 'error');
}

async function editYearBudget(year, catId) {
  try {
    const d = await api('GET', `/api/budget/year?year=${year}`);
    if (!d.ok) return;
    const budget = (d.data.budgets || []).find(b => b.category_id === catId);
    if (!budget) return;
    window._yearBudgetMode = true;
    window._editingBudgetCategory = catId;
    document.getElementById('budgetModalTitle').textContent = '编辑年度预算';
    document.getElementById('budgetFormPeriodLabel').textContent = '年份';
    document.getElementById('budgetFormMonth').value = year + '-01';
    document.getElementById('budgetFormAmount').value = budget.amount;
    const catD = await api('GET', '/api/categories?type=2');
    if (catD.ok) {
      document.getElementById('budgetFormCategory').innerHTML = '<option value="0">全部（总预算）</option>' + catD.data.map(c => `<option value="${c.id}">${escHtml(c.name)}</option>`).join('');
      document.getElementById('budgetFormCategory').value = catId;
    }
    openModal('budgetModal');
  } catch (e) {
    toast('加载预算信息失败', 'error');
  }
}

async function openAddBudget() {
  if (activeBudgetTab === 'year') { openAddYearBudget(); return; }
  window._editingBudgetCategory = null;
  window._yearBudgetMode = false;
  document.getElementById('budgetModalTitle').textContent = '设置月度预算';
  document.getElementById('budgetFormPeriodLabel').textContent = '月份';
  document.getElementById('budgetFormMonth').value = budgetMonth || nowMonth();
  document.getElementById('budgetFormAmount').value = '';
  const d = await api('GET', '/api/categories?type=2');
  if (d.ok) {
    document.getElementById('budgetFormCategory').innerHTML = '<option value="0">全部（总预算）</option>' + d.data.map(c => `<option value="${c.id}">${escHtml(c.name)}</option>`).join('');
  }
  openModal('budgetModal');
}

async function submitBudget() {
  try {
    if (window._yearBudgetMode) {
      const year = parseInt(document.getElementById('budgetFormMonth').value.slice(0, 4));
      const catId = parseInt(document.getElementById('budgetFormCategory').value);
      const amount = parseFloat(document.getElementById('budgetFormAmount').value);
      if (!amount || amount <= 0) { toast('请输入有效金额', 'error'); return; }
      const d = await api('POST', '/api/budget/year', { year, category_id: catId, amount });
      if (d.ok) { toast('年度预算已设置'); closeModal('budgetModal'); loadYearBudget(year); }
      else toast(d.error || '设置失败', 'error');
    } else {
      const month = document.getElementById('budgetFormMonth').value;
      const catId = parseInt(document.getElementById('budgetFormCategory').value);
      const amount = parseFloat(document.getElementById('budgetFormAmount').value);
      if (!amount || amount <= 0) { toast('请输入有效金额', 'error'); return; }
      // Delete existing budget if editing
      if (window._editingBudgetCategory) {
        await api('POST', '/api/budget/month/delete', { month, category_id: window._editingBudgetCategory });
      }
      const d = await api('POST', '/api/budget/month', { month, category_id: catId, amount });
      if (d.ok) { toast('预算已设置'); closeModal('budgetModal'); loadBudget(); }
      else toast(d.error || '设置失败', 'error');
    }
  } catch (e) {
    toast('设置失败: ' + e.message, 'error');
  }
}

function switchBudgetTab(tab) {
  activeBudgetTab = tab;
  document.getElementById('budgetMonthSection').style.display = tab === 'month' ? '' : 'none';
  document.getElementById('budgetYearSection').style.display = tab === 'year' ? '' : 'none';
  document.getElementById('budgetMonthNav').style.display = tab === 'month' ? '' : 'none';
  document.getElementById('budgetYearNav').style.display = tab === 'year' ? '' : 'none';
  document.querySelectorAll('.budget-tab').forEach(btn => btn.classList.toggle('active', btn.dataset.tab === tab));
  if (tab === 'month') loadBudget();
  else loadYearBudget(budgetYear);
}

async function loadYearBudget(year) {
  try {
    const reqId = ++_budgetReqId;
    if (!year || year <= 0) year = budgetYear || nowYear();
    budgetYear = year;
    document.getElementById('budgetYearLabel').textContent = year + '年';
    const d = await api('GET', `/api/budget/year?year=${year}`);
    if (!d.ok || reqId !== _budgetReqId) return;
    const data = d.data;
    const container = document.getElementById('yearBudgetCards');
    if (!data.budgets || data.budgets.length === 0) {
      container.innerHTML = '<div class="col-span-full empty-state"><div class="empty-state-icon">📅</div><p>还没有年度预算，点击右上角添加吧</p></div>';
      document.getElementById('budgetSummaryCard').style.display = 'none';
      return;
    }
    // Summary bar
    document.getElementById('budgetSummaryCard').style.display = '';
    document.getElementById('budgetSummarySpentLabel').textContent = '已支出 ' + fmt(data.total_spent) + ' / ' + fmt(data.total_budget);
    document.getElementById('budgetSummaryPct').textContent = data.total_progress_pct.toFixed(1) + '%';
    const bar = document.getElementById('budgetSummaryBar');
    bar.style.width = Math.min(data.total_progress_pct, 100) + '%';
    bar.className = 'progress-fill ' + (data.total_progress_pct > 100 ? 'progress-red' : data.total_progress_pct > 80 ? 'progress-yellow' : 'progress-green');
    document.getElementById('budgetSummary').innerHTML =
      `<span style="font-weight:600">${year}年预算</span>` +
      `<span style="color:${data.total_remaining >= 0 ? 'var(--success)' : 'var(--danger)'}">${data.total_remaining >= 0 ? '剩余 ' + fmt(data.total_remaining) : '超支 ' + fmt(Math.abs(data.total_remaining))}</span>`;

    container.innerHTML = data.budgets.map(b => {
      const pct = b.progress_pct;
      const barClass = pct > 100 ? 'progress-red' : pct > 80 ? 'progress-yellow' : 'progress-green';
      return `<div class="card budget-card" onclick="editYearBudget(${year},${b.category_id})">
        <div class="budget-card-header">
          <span class="budget-card-cat">${escHtml(b.category_name)}</span>
          <button class="btn btn-sm btn-ghost" onclick="event.stopPropagation();deleteYearBudget(${year},${b.category_id})" style="color:var(--text-3);padding:4px 6px">✕</button>
        </div>
        <div class="budget-card-numbers">
          <span>${fmt(b.spent)}</span>
          <span style="color:var(--text-3)">/ ${fmt(b.amount)}</span>
        </div>
        <div class="budget-card-footer">
          <div class="progress-bar" style="height:6px">
            <div class="progress-fill ${barClass}" style="width:${Math.min(pct,100)}%"></div>
          </div>
          <div class="flex justify-between" style="font-size:11px;margin-top:3px">
            <span style="color:${pct > 100 ? 'var(--danger)' : 'var(--text-3)'}">${pct.toFixed(1)}%</span>
            <span style="color:${b.remaining >= 0 ? 'var(--success)' : 'var(--danger)'}">${b.remaining >= 0 ? '剩余 ' + fmt(b.remaining) : '超支 ' + fmt(Math.abs(b.remaining))}</span>
          </div>
        </div>
      </div>`;
    }).join('');
  } catch (e) {
    toast('加载年度预算失败', 'error');
  }
}

async function openAddYearBudget() {
  window._yearBudgetMode = true;
  document.getElementById('budgetModalTitle').textContent = '设置年度预算';
  document.getElementById('budgetFormPeriodLabel').textContent = '年份';
  document.getElementById('budgetFormMonth').value = nowMonth();
  document.getElementById('budgetFormAmount').value = '';
  const d = await api('GET', '/api/categories?type=2');
  if (d.ok) {
    document.getElementById('budgetFormCategory').innerHTML = '<option value="0">全部（总预算）</option>' + d.data.map(c => `<option value="${c.id}">${escHtml(c.name)}</option>`).join('');
  }
  openModal('budgetModal');
}

async function deleteYearBudget(year, catId) {
  const ok = await showConfirm('确定删除此年度预算？');
  if (!ok) return;
  const d = await api('POST', '/api/budget/year/delete', { year, category_id: catId });
  if (d.ok) { toast('年度预算已删除'); loadYearBudget(year); }
  else toast(d.error || '删除失败', 'error');
}

function changeBudgetMonth(delta) {
  const p = parseMonth(budgetMonth);
  p.m += delta;
  if (p.m < 1) { p.m = 12; p.y--; }
  if (p.m > 12) { p.m = 1; p.y++; }
  budgetMonth = fmtMonth(p.y, p.m);
  document.getElementById('budgetMonthLabel').textContent = monthLabel(budgetMonth);
  if (activeBudgetTab === 'month') loadBudget();
}
function changeBudgetYear(delta) {
  budgetYear += delta;
  document.getElementById('budgetYearLabel').textContent = budgetYear + '年';
  loadYearBudget(budgetYear);
}

// ═══════════════════════════════════════════
//  BOOK MANAGEMENT
// ═══════════════════════════════════════════
function toggleBookDropdown() {
  const dd = document.getElementById('bookDropdown');
  dd.classList.toggle('show');
  if (dd.classList.contains('show')) loadBookDropdown();
}
document.addEventListener('click', e => {
  const dd = document.getElementById('bookDropdown');
  if (dd && dd.classList.contains('show') && !e.target.closest('.sidebar-book')) {
    dd.classList.remove('show');
  }
});

async function loadBookDropdown() {
  const d = await api('GET', '/api/books');
  if (!d.ok) return;
  const data = d.data;
  const list = document.getElementById('bookDropdownList');
  list.innerHTML = data.books.map(b => `
    <div class="book-dd-item ${b.id === data.current_id ? 'active' : ''}" onclick="${b.id !== data.current_id ? `switchBook(${b.id})` : ''}">
      <span>${b.is_default ? '📕' : '📓'} ${escHtml(b.name)}</span>
      ${b.id === data.current_id ? '<span class="badge badge-neutral" style="font-size:10px">✓</span>' : ''}
    </div>
  `).join('');
}

async function switchBook(id) {
  document.getElementById('bookDropdown').classList.remove('show');
  const d = await api('POST', `/api/book/${id}/switch`);
  if (d.ok) {
    toast('已切换账本');
    location.reload();
  } else toast(d.error || '切换失败', 'error');
}

async function openBookModal() {
  document.getElementById('bookDropdown').classList.remove('show');
  document.getElementById('bookNewName').value = '';
  const d = await api('GET', '/api/books');
  if (!d.ok) return;
  const data = d.data;
  document.getElementById('bookList').innerHTML =
    '<div style="font-size:12px;font-weight:600;color:var(--text-3);margin-bottom:8px">已有账本</div>' +
    data.books.map(b => `
      <div class="cat-item">
        <span style="font-weight:500;font-size:13px">${b.is_default ? '📕' : '📓'} ${escHtml(b.name)}</span>
        <span style="font-size:11px;color:var(--text-3)">${b.is_default ? '默认' : `<button class="btn btn-sm btn-ghost" onclick="deleteBook(${b.id},'${escAttr(b.name)}')" style="color:var(--danger);padding:4px 6px;font-size:11px">删除</button>`}</span>
      </div>
    `).join('');
  openModal('bookModal');
}

async function createBook() {
  const name = document.getElementById('bookNewName').value.trim();
  if (!name) { toast('请输入账本名称', 'error'); return; }
  const d = await api('POST', '/api/book', { name });
  if (d.ok) { toast('账本已创建'); openBookModal(); }
  else toast(d.error || '创建失败', 'error');
}

async function deleteBook(id, name) {
  const ok = await showConfirm(`确定删除账本"${name}"？`);
  if (!ok) return;
  const d = await api('DELETE', '/api/book/' + id);
  if (d.ok) { toast('账本已删除'); openBookModal(); }
  else toast(d.error || '删除失败', 'error');
}

// ═══════════════════════════════════════════
//  CHARTS — Dark mode aware
// ═══════════════════════════════════════════
function chartTheme() {
  const isDark = document.documentElement.getAttribute('data-theme') === 'dark';
  return {
    grid: isDark ? 'rgba(255,255,255,.06)' : 'rgba(0,0,0,.04)',
    text: isDark ? '#9ca3af' : '#9ca3af',
    tooltipBg: isDark ? 'rgba(30,30,40,.95)' : 'rgba(15,23,42,.9)',
    empty: isDark ? '#374151' : '#e2e8f0',
    lineFill: isDark ? 'rgba(239,68,68,.15)' : 'rgba(239,68,68,.2)',
    lineFillEnd: isDark ? 'rgba(239,68,68,.01)' : 'rgba(239,68,68,.01)',
    barGradStart: isDark ? 'rgba(59,130,246,.6)' : 'rgba(37,99,235,.7)',
    barGradEnd: isDark ? 'rgba(59,130,246,.05)' : 'rgba(37,99,235,.08)',
  };
}

const chartDefaults = {
  plugins: {
    legend: {
      position: 'bottom',
      labels: { padding: 12, usePointStyle: true, pointStyle: 'circle', font: { size: 11, family: '-apple-system, sans-serif' } }
    },
    tooltip: {
      backgroundColor: chartTheme().tooltipBg, padding: 8,
      titleFont: { size: 12 }, bodyFont: { size: 12 },
      cornerRadius: 6, displayColors: true
    }
  }
};

function getChartDefaults() {
  const t = chartTheme();
  return {
    plugins: {
      legend: {
        position: 'bottom',
        labels: { padding: 12, usePointStyle: true, pointStyle: 'circle', font: { size: 11, family: '-apple-system, sans-serif' }, color: t.text }
      },
      tooltip: {
        backgroundColor: t.tooltipBg, padding: 8,
        titleFont: { size: 12 }, bodyFont: { size: 12 },
        cornerRadius: 6, displayColors: true
      }
    }
  };
}

function renderPieChart(canvasId, data, colors) {
  if (charts[canvasId]) { charts[canvasId].destroy(); }
  const ctx = document.getElementById(canvasId);
  if (!ctx) return;
  const t = chartTheme();
  if (!data || data.length === 0) {
    charts[canvasId] = new Chart(ctx, {
    type: 'doughnut',
    data: { labels: ['暂无数据'], datasets: [{ data: [1], backgroundColor: [t.empty] }] },
    options: { responsive: true, maintainAspectRatio: false, cutout: '65%', ...getChartDefaults() }
  });
    return;
  }
  charts[canvasId] = new Chart(ctx, {
    type: 'doughnut',
    data: { labels: data.map(x => x.name), datasets: [{ data: data.map(x => x.amount), backgroundColor: colors.slice(0, data.length), borderWidth: 0, hoverOffset: 6 }] },
    options: { responsive: true, maintainAspectRatio: false, cutout: '65%', ...getChartDefaults() }
  });
}

function renderLineChart(canvasId, data) {
  if (charts[canvasId]) { charts[canvasId].destroy(); }
  const ctx = document.getElementById(canvasId);
  if (!ctx) return;
  const t = chartTheme();
  if (!data || data.length === 0) {
    charts[canvasId] = new Chart(ctx, {
      type: 'line',
      data: { labels: ['暂无数据'], datasets: [{ label: '每日支出', data: [0], borderColor: t.text, backgroundColor: t.empty }] },
      options: { responsive: true, plugins: { legend: { display: false } } }
    });
    return;
  }
  const values = data.map(x => x.amount);
  const gradient = ctx.getContext('2d').createLinearGradient(0, 0, 0, 180);
  gradient.addColorStop(0, t.lineFill);
  gradient.addColorStop(1, t.lineFillEnd);
  charts[canvasId] = new Chart(ctx, {
    type: 'line',
    data: {
      labels: data.map(x => x.name.slice(5)),
      datasets: [{ label: '每日支出', data: values, borderColor: '#ef4444', backgroundColor: gradient, borderWidth: 2, fill: true, tension: .35, pointRadius: 2, pointBackgroundColor: '#ef4444', pointHoverRadius: 4 }]
    },
    options: {
      responsive: true, maintainAspectRatio: false,
      plugins: { legend: { display: false } },
      scales: {
        x: { ticks: { maxTicksLimit: 8, font: { size: 10 }, color: t.text }, grid: { display: false } },
        y: { ticks: { font: { size: 10 }, color: t.text }, grid: { color: t.grid } }
      }
    }
  });
}

function renderBarChart(canvasId, data, label) {
  if (charts[canvasId]) { charts[canvasId].destroy(); }
  const ctx = document.getElementById(canvasId);
  if (!ctx) return;
  const t = chartTheme();
  if (!data || data.length === 0) {
    charts[canvasId] = new Chart(ctx, {
      type: 'bar',
      data: { labels: ['暂无数据'], datasets: [{ label, data: [0], backgroundColor: t.empty }] },
      options: { responsive: true, plugins: { legend: { display: false } } }
    });
    return;
  }
  const gradient = ctx.getContext('2d').createLinearGradient(0, 0, 0, 200);
  gradient.addColorStop(0, t.barGradStart);
  gradient.addColorStop(1, t.barGradEnd);
  charts[canvasId] = new Chart(ctx, {
    type: 'bar',
    data: { labels: data.map(x => x.name), datasets: [{ label, data: data.map(x => x.amount), backgroundColor: gradient, borderColor: '#3b82f6', borderWidth: 1, borderRadius: 4, borderSkipped: false }] },
    options: {
      responsive: true,
      maintainAspectRatio: false,
      plugins: { legend: { display: false }, tooltip: getChartDefaults().plugins.tooltip },
      scales: {
        y: { beginAtZero: true, grid: { color: t.grid }, ticks: { color: t.text, font: { size: 10 } } },
        x: { grid: { display: false }, ticks: { font: { size: 10 } } }
      }
    }
  });
}

// ═══════════════════════════════════════════
//  INIT
// ═══════════════════════════════════════════
async function initApp() {
  document.getElementById('navbarTitle').textContent = '仪表盘';
  recMonth = nowMonth(); statMonth = nowMonth(); budgetMonth = nowMonth();
  statYear = nowYear(); budgetYear = nowYear();

  document.getElementById('budgetMonthLabel').textContent = monthLabel(budgetMonth);
  document.getElementById('budgetYearLabel').textContent = budgetYear + '年';
  document.getElementById('recMonthLabel').textContent = monthLabel(recMonth);
  document.getElementById('statMonthLabel').textContent = monthLabel(statMonth);
  document.getElementById('statYearLabel').textContent = statYear + '年';

  await loadDashboard();
}

// ─── Boot ───
checkAuth();
