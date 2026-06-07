/* ============================================================
   LOCATION HISTORY — JavaScript
   Loads GPS trail and draws on Leaflet map
   ============================================================ */

(function () {
    'use strict';

    const deviceId = document.body.dataset.deviceId;
    const $tbody   = document.getElementById('locTableBody');
    const $count   = document.getElementById('trailCount');

    // ── Sidebar toggle ──
    const sidebar = document.getElementById('sidebar');
    const toggle  = document.getElementById('sidebarToggle');
    const overlay = document.getElementById('sidebarOverlay');
    if (toggle) toggle.addEventListener('click', () => { sidebar.classList.toggle('open'); overlay.classList.toggle('active'); });
    if (overlay) overlay.addEventListener('click', () => { sidebar.classList.remove('open'); overlay.classList.remove('active'); });

    // ── Map init ──
    const map = L.map('locMap').setView([13.75, 121.05], 12);  // Default to Batangas area
    L.tileLayer('https://{s}.basemaps.cartocdn.com/dark_all/{z}/{x}/{y}{r}.png', {
        attribution: '&copy; CartoDB',
        maxZoom: 19
    }).addTo(map);

    let trailLine   = null;
    let trailMarkers = [];

    // ── Load trail ──
    document.getElementById('btnLoadTrail').addEventListener('click', loadTrail);

    // Auto-load today's trail on page load
    const today = new Date().toISOString().split('T')[0];
    document.getElementById('locFrom').value = today;
    document.getElementById('locTo').value   = today;
    loadTrail();

    async function loadTrail() {
        const from = document.getElementById('locFrom').value;
        const to   = document.getElementById('locTo').value;
        const params = new URLSearchParams();
        if (from) params.set('date_from', from);
        if (to)   params.set('date_to', to);
        params.set('limit', 1000);

        try {
            const resp = await fetch(`/api/location-history/${deviceId}?${params}`);
            const data = await resp.json();
            if (!data.success) return;

            const points = data.points || [];
            $count.textContent = points.length;
            renderTable(points);
            drawTrail(points);
        } catch (e) {
            console.error('Failed to load trail', e);
        }
    }

    function renderTable(points) {
        if (!points.length) {
            $tbody.innerHTML = '<tr><td colspan="5" class="empty-cell">No location data for this range</td></tr>';
            return;
        }

        $tbody.innerHTML = points.map((pt, i) => {
            const time = formatTime(pt.timestamp);
            const lat  = Number(pt.latitude).toFixed(5);
            const lng  = Number(pt.longitude).toFixed(5);
            const spd  = pt.speed != null ? pt.speed.toFixed(1) + ' km/h' : '—';
            const sts  = pt.sos_status || 'Idle';
            const dotClass = sts === 'Active' ? 'active' : sts === 'Geofence' ? 'geofence' : 'idle';

            return `<tr data-idx="${i}" data-lat="${pt.latitude}" data-lng="${pt.longitude}">
                <td>${time}</td>
                <td>${lat}</td>
                <td>${lng}</td>
                <td>${spd}</td>
                <td><span class="status-dot ${dotClass}"></span>${sts}</td>
            </tr>`;
        }).join('');

        // Click row → pan map to point
        $tbody.querySelectorAll('tr[data-idx]').forEach(row => {
            row.addEventListener('click', () => {
                const lat = parseFloat(row.dataset.lat);
                const lng = parseFloat(row.dataset.lng);
                map.setView([lat, lng], 16);
                // Highlight
                $tbody.querySelectorAll('tr').forEach(r => r.classList.remove('active'));
                row.classList.add('active');
            });
        });
    }

    function drawTrail(points) {
        // Clear old
        if (trailLine) { map.removeLayer(trailLine); trailLine = null; }
        trailMarkers.forEach(m => map.removeLayer(m));
        trailMarkers = [];

        if (!points.length) return;

        const coords = points.map(p => [p.latitude, p.longitude]);

        // Draw polyline trail
        trailLine = L.polyline(coords, {
            color: '#4CAF50',
            weight: 3,
            opacity: 0.8,
            dashArray: '6, 4'
        }).addTo(map);

        // Start marker (green)
        const startPt = points[0];
        const startMarker = L.circleMarker([startPt.latitude, startPt.longitude], {
            radius: 7,
            fillColor: '#4CAF50',
            color: '#fff',
            weight: 2,
            fillOpacity: 1
        }).addTo(map).bindPopup(`<b>Start</b><br>${formatTime(startPt.timestamp)}`);
        trailMarkers.push(startMarker);

        // End marker (red)
        const endPt = points[points.length - 1];
        const endMarker = L.circleMarker([endPt.latitude, endPt.longitude], {
            radius: 7,
            fillColor: '#f44336',
            color: '#fff',
            weight: 2,
            fillOpacity: 1
        }).addTo(map).bindPopup(`<b>Latest</b><br>${formatTime(endPt.timestamp)}`);
        trailMarkers.push(endMarker);

        // SOS points (red larger dots)
        points.forEach(pt => {
            if (pt.sos_status === 'Active') {
                const m = L.circleMarker([pt.latitude, pt.longitude], {
                    radius: 5,
                    fillColor: '#f44336',
                    color: '#f44336',
                    weight: 1,
                    fillOpacity: 0.7
                }).addTo(map).bindPopup(`<b>SOS Active</b><br>${formatTime(pt.timestamp)}`);
                trailMarkers.push(m);
            }
        });

        // Fit map to trail
        map.fitBounds(trailLine.getBounds().pad(0.1));
    }

    function formatTime(ts) {
        if (!ts) return '—';
        const d = new Date(ts);
        if (isNaN(d)) return ts;
        return d.toLocaleString('en-US', {
            hour: '2-digit', minute: '2-digit', second: '2-digit',
            hour12: true
        });
    }
})();
