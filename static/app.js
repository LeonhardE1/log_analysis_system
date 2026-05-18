// ---- 状态变量 ----
var currentWord    = '';
var currentLevel   = '';   // 空字符串表示不过滤级别
var currentPage    = 1;
var pageSize       = 20;
var totalResults   = 0;

// ---- 工具函数 ----
function levelClass(level) {
    var map = {
        'ERROR': 'badge-error',
        'WARN':  'badge-warn',
        'INFO':  'badge-info',
        'DEBUG': 'badge-debug'
    };
    return map[level] || 'badge-debug';
}

function escHtml(s) {
    return String(s)
        .replace(/&/g, '&amp;')
        .replace(/</g, '&lt;')
        .replace(/>/g, '&gt;')
        .replace(/"/g, '&quot;');
}

// ---- 搜索 ----
async function doSearch() {
    var word = document.getElementById('keywordInput').value.trim();
    if (!word) { showError('请输入搜索关键词'); return; }

    // 若有级别过滤，自动在关键词前拼上 level:XXX 前缀
    var queryWord = currentLevel ? ('level:' + currentLevel + ' ' + word) : word;

    hideError();
    showLoading();

    try {
        var url = '/search?word=' + encodeURIComponent(queryWord) +
                  '&page=' + currentPage + '&size=' + pageSize;
        var res = await fetch(url);
        var json = await res.json();

        if (json.code !== 0) {
            showError('搜索出错：' + (json.error || '未知错误'));
            hideLoading();
            return;
        }

        totalResults = json.total || 0;
        renderResults(json.data || []);
        renderPagination();
        hideLoading();
    } catch (e) {
        hideLoading();
        showError('请求失败：' + e.message);
        renderResults([]);
    }
}

// ---- 渲染结果列表 ----
function renderResults(data) {
    var headerEl  = document.getElementById('resultHeader');
    var countEl   = document.getElementById('resultCount');
    var kwEl      = document.getElementById('resultKeyword');
    var emptyEl   = document.getElementById('emptyState');
    var listEl    = document.getElementById('logList');

    if (data.length === 0) {
        headerEl.style.display = 'none';
        emptyEl.style.display  = 'block';
        listEl.innerHTML       = '';
        return;
    }

    headerEl.style.display = 'flex';
    countEl.textContent = '共找到 ' + totalResults + ' 条结果';
    kwEl.textContent    = currentLevel ? ('级别：' + currentLevel) : '';

    emptyEl.style.display = 'none';
    listEl.innerHTML = data.map(function(item) {
        var scoreStr = item.score ? ('<span class="score-badge">相关度：' + item.score.toFixed(2) + '</span>') : '';
        return '<div class="log-item" onclick="showDetail(' + item.id + ')">' +
            '<div class="log-left">' +
            '<span class="log-badge ' + levelClass(item.level) + '">' + escHtml(item.level || '-') + '</span>' +
            '<div>' +
            '<div class="log-id">日志 #' + item.id + ' ' + scoreStr + '</div>' +
            '<div class="log-time">' + escHtml(item.time || '') + '</div>' +
            '</div></div>' +
            '<span class="log-right">查看详情 &#8594;</span></div>';
    }).join('');
}

// ---- 渲染分页控件 ----
function renderPagination() {
    var area = document.getElementById('paginationArea');
    var totalPages = Math.ceil(totalResults / pageSize) || 1;

    if (totalResults <= pageSize) {
        area.style.display = 'none';
        return;
    }

    area.style.display = 'flex';
    var html = '';

    // 上一页按钮
    html += '<button class="page-btn" ' + (currentPage <= 1 ? 'disabled' : '') +
            ' onclick="goPage(' + (currentPage - 1) + ')">&laquo; 上一页</button>';

    // 页码（显示当前页前后各2页）
    for (var p = 1; p <= totalPages; p++) {
        if (p === 1 || p === totalPages || (p >= currentPage - 2 && p <= currentPage + 2)) {
            html += '<button class="page-btn" ' + (p === currentPage ? 'style="background:#4a90e2;color:white;border-color:#4a90e2"' : '') +
                    ' onclick="goPage(' + p + ')">' + p + '</button>';
        } else if (p === currentPage - 3 || p === currentPage + 3) {
            html += '<span style="color:#ccc;padding:0 4px">...</span>';
        }
    }

    // 下一页按钮
    html += '<button class="page-btn" ' + (currentPage >= totalPages ? 'disabled' : '') +
            ' onclick="goPage(' + (currentPage + 1) + ')">下一页 &raquo;</button>';

    html += '<span class="page-info">第 ' + currentPage + ' / ' + totalPages + ' 页</span>';

    area.innerHTML = html;
}

function goPage(p) {
    currentPage = p;
    doSearch();
    window.scrollTo({ top: 0, behavior: 'smooth' });
}

// ---- 级别过滤 ----
function setFilter(level) {
    currentLevel = level;
    currentPage  = 1;
    document.querySelectorAll('.filter-btn').forEach(function(btn) {
        btn.classList.toggle('active', btn.dataset.level === level);
    });
    document.getElementById('clearBtn').style.display = level ? 'inline' : 'none';
    if (currentWord) doSearch();
}

function clearFilter() { setFilter(''); }

// ---- 详情弹窗 ----
async function showDetail(id) {
    var item = null;
    try {
        var res  = await fetch('/log?id=' + id);
        var json = await res.json();
        item = json;
    } catch (e) {
        return;
    }

    if (!item || item.code !== 0) return;

    var badgeClass = levelClass(item.level);
    var levelDisplay = '<span class="log-badge ' + badgeClass + '">' + escHtml(item.level || '-') + '</span>';
    var modalBody = document.getElementById('modalBody');
    modalBody.innerHTML =
        '<div class="modal-row"><div class="modal-key">编号</div><div class="modal-val">' + item.id + '</div></div>' +
        '<div class="modal-row"><div class="modal-key">时间</div><div class="modal-val">' + escHtml(item.time || '-') + '</div></div>' +
        '<div class="modal-row"><div class="modal-key">级别</div><div class="modal-val">' + levelDisplay + '</div></div>' +
        '<div class="modal-row"><div class="modal-key">内容</div><div class="modal-val"><div class="modal-content-box">' + escHtml(item.content || '-') + '</div></div></div>';
    document.getElementById('modalOverlay').classList.add('open');
}

function closeModal() {
    document.getElementById('modalOverlay').classList.remove('open');
}

// ---- Loading / Error ----
function showLoading() {
    document.getElementById('loading').style.display = 'block';
    document.getElementById('resultsArea').style.display = 'none';
}

function hideLoading() {
    document.getElementById('loading').style.display = 'none';
    document.getElementById('resultsArea').style.display = 'block';
}

function showError(msg) {
    var el = document.getElementById('errorMsg');
    el.textContent = msg;
    el.style.display = 'block';
}

function hideError() {
    document.getElementById('errorMsg').style.display = 'none';
}

// ESC 键关闭弹窗
document.addEventListener('keydown', function(e) {
    if (e.key === 'Escape') closeModal();
});
