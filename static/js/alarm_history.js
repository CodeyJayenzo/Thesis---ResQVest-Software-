/* ============================================================
   ALARM HISTORY — JavaScript
   Fetches, filters, paginates, and displays alarm events
   ============================================================ */

(function () {
    'use strict';

    // ── State ──
    let allEvents   = [];
    let currentPage  = 1;
    const PAGE_SIZE  = 50;
    let totalEvents  = 0;
    let currentEventId = null;

    // ── DOM refs ──
    const $body       = document.getElementById('alarmTableBody');
    const $totalAlarm = document.getElementById('totalAlarms');
    const $sosCount   = document.getElementById('sosCount');
    const $geoCount   = document.getElementById('geofenceCount');
    const $sigCount   = document.getElementById('signalCount');
    const $pageInfo   = document.getElementById('pageInfo');
    const $btnPrev    = document.getElementById('btnPrev');
    const $btnNext    = document.getElementById('btnNext');
    const $modal      = document.getElementById('detailModal');
    const $modalBody  = document.getElementById('modalBody');
    const $modalNotes = document.getElementById('modalNotes');

    // ── Sidebar Toggle (reuse dashboard logic) ──
    const sidebar   = document.getElementById('sidebar');
    const sidebarToggle = document.getElementById('sidebarToggle');
    const overlay   = document.getElementById('sidebarOverlay');

    if (sidebarToggle) {
        sidebarToggle.addEventListener('click', () => {
            sidebar.classList.toggle('open');
            overlay.classList.toggle('active');
        });
    }
    if (overlay) {
        overlay.addEventListener('click', () => {
            sidebar.classList.remove('open');
            overlay.classList.remove('active');
        });
    }

    // ── Fetch alarm history ──
    async function fetchAlarms() {
        const params = new URLSearchParams();
        const type   = document.getElementById('filterType').value;
        const status = document.getElementById('filterStatus').value;
        const device = document.getElementById('filterDevice').value.trim();
        const from   = document.getElementById('filterFrom').value;
        const to     = document.getElementById('filterTo').value;

        if (type)   params.set('event_type', type);
        if (status) params.set('status', status);
        if (device) params.set('device_id', device);
        if (from)   params.set('date_from', from);
        if (to)     params.set('date_to', to);
        params.set('limit', PAGE_SIZE);
        params.set('skip', (currentPage - 1) * PAGE_SIZE);

        try {
            const resp = await fetch(`/api/alarm-history?${params}`);
            const data = await resp.json();
            if (data.success) {
                allEvents   = data.events || [];
                totalEvents = data.total  || 0;
                renderTable();
                updateSummary();
                updatePagination();
            }
        } catch (e) {
            console.error('Failed to fetch alarm history', e);
        }
    }

    // ── Render table rows ──
    function renderTable() {
        if (!allEvents.length) {
            $body.innerHTML = '<tr class="empty-row"><td colspan="8">No alarm events found</td></tr>';
            return;
        }

        $body.innerHTML = allEvents.map(ev => {
            const time = formatTime(ev.timestamp);
            const typeBadge  = badgeType(ev.event_type);
            const statBadge  = badgeStatus(ev.status);
            const location   = ev.latitude && ev.longitude
                ? `<a class="loc-link" href="https://maps.google.com/?q=${ev.latitude},${ev.longitude}" target="_blank">${Number(ev.latitude).toFixed(5)}, ${Number(ev.longitude).toFixed(5)}</a>`
                : '<span style="color:var(--text-muted)">—</span>';
            const resolver = ev.resolved_by || ev.triggered_by || '—';
            const notes   = ev.notes ? truncate(ev.notes, 30) : '—';
            const eid     = ev._id || ev.event_id || '';

            return `<tr>
                <td>${time}</td>
                <td><strong>${ev.device_id || '—'}</strong></td>
                <td>${typeBadge}</td>
                <td>${statBadge}</td>
                <td>${location}</td>
                <td>${resolver}</td>
                <td>${notes}</td>
                <td><button class="btn-action" data-id="${eid}">View</button></td>
            </tr>`;
        }).join('');

        // Attach view handlers
        $body.querySelectorAll('.btn-action').forEach(btn => {
            btn.addEventListener('click', () => openDetail(btn.dataset.id));
        });
    }

    // ── Summary counts (fetch all-type counts) ──
    async function updateSummary() {
        try {
            const [sosRes, geoRes, sigRes] = await Promise.all([
                fetch('/api/alarm-history?event_type=SOS&limit=0').then(r => r.json()),
                fetch('/api/alarm-history?event_type=GEOFENCE&limit=0').then(r => r.json()),
                fetch('/api/alarm-history?event_type=SIGNAL_LOST&limit=0').then(r => r.json()),
            ]);
            $totalAlarm.textContent = totalEvents;
            $sosCount.textContent   = sosRes.total || 0;
            $geoCount.textContent   = geoRes.total || 0;
            $sigCount.textContent   = sigRes.total || 0;
        } catch (e) {
            $totalAlarm.textContent = totalEvents;
        }
    }

    // ── Pagination ──
    function updatePagination() {
        const maxPage = Math.max(1, Math.ceil(totalEvents / PAGE_SIZE));
        $pageInfo.textContent = `Page ${currentPage} of ${maxPage}`;
        $btnPrev.disabled = currentPage <= 1;
        $btnNext.disabled = currentPage >= maxPage;
    }

    $btnPrev.addEventListener('click', () => { if (currentPage > 1) { currentPage--; fetchAlarms(); } });
    $btnNext.addEventListener('click', () => { currentPage++; fetchAlarms(); });

    // ── Filters ──
    document.getElementById('btnApplyFilter').addEventListener('click', () => {
        currentPage = 1;
        fetchAlarms();
    });

    document.getElementById('btnClearFilter').addEventListener('click', () => {
        document.getElementById('filterType').value   = '';
        document.getElementById('filterStatus').value = '';
        document.getElementById('filterDevice').value = '';
        document.getElementById('filterFrom').value   = '';
        document.getElementById('filterTo').value     = '';
        currentPage = 1;
        fetchAlarms();
    });

    // ── Detail Modal ──
    async function openDetail(eventId) {
        if (!eventId) return;
        currentEventId = eventId;
        try {
            const resp = await fetch(`/api/alarm-history/${eventId}`);
            const data = await resp.json();
            if (!data.success) return;
            const ev = data.event;

            $modalBody.innerHTML = `
                <div class="detail-row"><span class="detail-label">Event ID</span><span class="detail-value">${ev._id || eventId}</span></div>
                <div class="detail-row"><span class="detail-label">Device</span><span class="detail-value">${ev.device_id || '—'}</span></div>
                <div class="detail-row"><span class="detail-label">Type</span><span class="detail-value">${badgeType(ev.event_type)}</span></div>
                <div class="detail-row"><span class="detail-label">Status</span><span class="detail-value">${badgeStatus(ev.status)}</span></div>
                <div class="detail-row"><span class="detail-label">Triggered</span><span class="detail-value">${formatTime(ev.timestamp)}</span></div>
                <div class="detail-row"><span class="detail-label">Alert ID</span><span class="detail-value">${ev.alert_id || '—'}</span></div>
                <div class="detail-row"><span class="detail-label">Location</span><span class="detail-value">${ev.latitude ? ev.latitude.toFixed(5) + ', ' + ev.longitude.toFixed(5) : '—'}</span></div>
                <div class="detail-row"><span class="detail-label">Triggered By</span><span class="detail-value">${ev.triggered_by || '—'}</span></div>
                <div class="detail-row"><span class="detail-label">Resolved By</span><span class="detail-value">${ev.resolved_by || '—'}</span></div>
                ${ev.resolution_time_seconds ? `<div class="detail-row"><span class="detail-label">Resolution Time</span><span class="detail-value">${Math.round(ev.resolution_time_seconds / 60)} min</span></div>` : ''}
            `;
            $modalNotes.value = ev.notes || '';
            $modal.classList.add('active');
        } catch (e) {
            console.error('Failed to load event detail', e);
        }
    }

    document.getElementById('modalClose').addEventListener('click', () => {
        $modal.classList.remove('active');
        currentEventId = null;
    });

    $modal.addEventListener('click', (e) => {
        if (e.target === $modal) {
            $modal.classList.remove('active');
            currentEventId = null;
        }
    });

    document.getElementById('btnSaveNotes').addEventListener('click', async () => {
        if (!currentEventId) return;
        try {
            await fetch(`/api/alarm-history/${currentEventId}/notes`, {
                method: 'POST',
                headers: { 'Content-Type': 'application/json' },
                body: JSON.stringify({ notes: $modalNotes.value })
            });
            $modal.classList.remove('active');
            fetchAlarms();
        } catch (e) {
            console.error('Failed to save notes', e);
        }
    });

    // ── Helpers ──
    function formatTime(ts) {
        if (!ts) return '—';
        const d = new Date(ts);
        if (isNaN(d)) return ts;
        return d.toLocaleString('en-US', {
            month: 'short', day: 'numeric',
            hour: '2-digit', minute: '2-digit',
            hour12: true
        });
    }

    function badgeType(type) {
        const map = {
            SOS:         '<span class="badge badge-sos">SOS</span>',
            GEOFENCE:    '<span class="badge badge-geofence">Geofence</span>',
            SIGNAL_LOST: '<span class="badge badge-signal">Signal Lost</span>',
        };
        return map[type] || `<span class="badge">${type || '—'}</span>`;
    }

    function badgeStatus(status) {
        const map = {
            triggered:    '<span class="badge badge-triggered">Triggered</span>',
            resolved:     '<span class="badge badge-resolved">Resolved</span>',
            false_alarm:  '<span class="badge badge-false">False Alarm</span>',
            victim_saved: '<span class="badge badge-saved">Victim Saved</span>',
        };
        return map[status] || `<span class="badge">${status || '—'}</span>`;
    }

    function truncate(str, len) {
        return str.length > len ? str.slice(0, len) + '…' : str;
    }

    // ── Init ──
    fetchAlarms();
})();
