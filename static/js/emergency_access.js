// ============================================================
// EMERGENCY ACCESS   /emergency page
// ============================================================
// CODE-ENTRY FLOW:
//   1. User lands on code entry form (6 digit inputs)
//   2. Submits code → POST /api/emergency/by-code
//   3. Valid  → activates emergency page with live map
//   4. Invalid → error message
//   5. Closed → "Emergency Closed" message
//
// RESPOND       POST /api/sos/<id>/responding
// CANNOT RESPOND  confirm → POST /api/sos/<id>/decline
// VICTIM SAVED    confirm → POST /api/sos/<id>/victim-saved
// Live polling every 2s for GPS, battery, status, state
//
// ★ BATCH MODE: one access code → multiple SOS devices on map
//   New devices auto-appear when they trigger SOS
// ============================================================

/* ── Global state ─────────────────────────────────── */
let _map       = null;
let _marker    = null;      // single-device mode only
let _myMarker  = null;
let _alertId   = null;
let _deviceId  = null;      // single-device mode only
let _accessKey = null;
let _liveTimer = null;
let _responded = false;
let _declined  = false;
let _sosEnded  = false;
let _hotlineName    = '';
let _emergencyState = '';

// ★ Batch mode
let _isBatch        = false;
let _deviceIds      = [];           // list of device IDs in this batch
let _victimMarkers  = {};           // deviceId → L.circleMarker
let _deviceColors   = {};           // deviceId → color string

/* ── Boot ──────────────────────────────────────────── */
document.addEventListener('DOMContentLoaded', _boot);

function _boot() {
    _wireCodeInputs();
}

/* ============================================================
   CODE ENTRY
============================================================ */
function _wireCodeInputs() {
    var inputs = _getCodeInputs();
    inputs.forEach(function(inp, i) {
        // Auto-advance on letter entry
        inp.addEventListener('input', function() {
            this.value = this.value.replace(/[^A-Za-z]/g, '').toUpperCase();
            if (this.value.length === 1 && i < inputs.length - 1) {
                inputs[i + 1].focus();
            }
            // Auto-submit when all 6 filled
            if (_getCodeValue().length === 6) {
                submitCode();
            }
        });
        // Backspace goes to previous input
        inp.addEventListener('keydown', function(e) {
            if (e.key === 'Backspace' && !this.value && i > 0) {
                inputs[i - 1].focus();
                inputs[i - 1].value = '';
            }
            if (e.key === 'Enter') {
                submitCode();
            }
        });
        // Allow paste of full 6-letter code
        inp.addEventListener('paste', function(e) {
            e.preventDefault();
            var paste = (e.clipboardData || window.clipboardData).getData('text').replace(/[^A-Za-z]/g, '').toUpperCase();
            if (paste.length >= 6) {
                for (var j = 0; j < 6; j++) {
                    inputs[j].value = paste[j] || '';
                }
                inputs[5].focus();
                submitCode();
            }
        });
    });
    // Focus first input
    if (inputs[0]) inputs[0].focus();
}

function _getCodeInputs() {
    var arr = [];
    for (var i = 1; i <= 6; i++) {
        var el = document.getElementById('codeInput' + i);
        if (el) arr.push(el);
    }
    return arr;
}

function _getCodeValue() {
    return _getCodeInputs().map(function(inp) { return inp.value; }).join('');
}

async function submitCode() {
    var code = _getCodeValue();
    if (code.length !== 6) {
        _showCodeError('Please enter all 6 letters.');
        return;
    }

    // Disable UI while validating
    var btn = document.getElementById('btnSubmitCode');
    btn.disabled = true;
    _hideCodeError();
    _showCodeSpinner(true);

    try {
        var r = await fetch('/api/emergency/by-code', {
            method: 'POST',
            headers: { 'Content-Type': 'application/json' },
            body: JSON.stringify({ code: code })
        });
        var d = await r.json();

        if (r.status === 404) {
            _showCodeError('Invalid Code. Please check and try again.');
            _clearCodeInputs();
            btn.disabled = false;
            _showCodeSpinner(false);
            return;
        }
        if (r.status === 410) {
            var state = d.state || 'RESOLVED';
            if (state === 'FALSE_ALARM') {
                _showCodeError('This emergency was marked as a false alarm. Code is no longer valid.');
            } else {
                _showCodeError('This emergency has been resolved. Code is no longer active.');
            }
            btn.disabled = false;
            _showCodeSpinner(false);
            return;
        }
        if (!r.ok || !d.success) {
            _showCodeError(d.error || 'Something went wrong. Try again.');
            btn.disabled = false;
            _showCodeSpinner(false);
            return;
        }

        // ✅ Valid code — activate emergency page
        _accessKey = code;
        _alertId   = d.alert_id;
        _isBatch   = !!d.batch;
        _hotlineName = d.notified_hotline_name || '';
        _emergencyState = d.emergency_state || 'SOS_TRIGGERED';

        if (_isBatch) {
            _deviceIds = d.device_ids || [];
            _deviceId  = _deviceIds[0] || null;
        } else {
            _deviceId  = d.device_id;
            _deviceIds = _deviceId ? [_deviceId] : [];
        }

        _showCodeSpinner(false);
        _activatePage(d);

    } catch (e) {
        _showCodeError('Network error. Check your connection.');
        btn.disabled = false;
        _showCodeSpinner(false);
    }
}

function _showCodeError(msg) {
    var el = document.getElementById('codeError');
    if (el) { el.textContent = msg; el.style.display = 'block'; }
}
function _hideCodeError() {
    var el = document.getElementById('codeError');
    if (el) el.style.display = 'none';
}
function _showCodeSpinner(show) {
    var el = document.getElementById('codeSpinner');
    if (el) el.style.display = show ? 'flex' : 'none';
}
function _clearCodeInputs() {
    _getCodeInputs().forEach(function(inp) { inp.value = ''; });
    var first = document.getElementById('codeInput1');
    if (first) first.focus();
}

/* ============================================================
   ACTIVATE EMERGENCY PAGE
============================================================ */
function _activatePage(d) {
    // Swap views
    _hide('codeSection');
    _show('emergencySection');

    if (_isBatch) {
        _setText('emDeviceLabel', _deviceIds.length + ' SOS Device' + (_deviceIds.length > 1 ? 's' : ''));
        // Show device list panel
        _buildDeviceListPanel(d.devices || []);
    } else {
        _setText('emDeviceLabel', 'Device: ' + (d.device_id || ''));
    }

    _updateHotlineIdentity();
    _updateStateBadge(d.emergency_state || 'SOS_TRIGGERED');
    _updateHotlineTracker(d);

    // If already responding, show responded bar
    if (d.emergency_responding || d.escalation_locked) {
        var who = d.responder_name || (d.assigned_responder && d.assigned_responder.name) || 'Emergency team';
        _showResponded(who);
        _hide('emActionArea');
    }

    // Init map
    if (_isBatch && d.devices && d.devices.length > 0) {
        var first = d.devices.find(function(v) { return v.latitude && v.longitude; }) || d.devices[0];
        _initMap(first.latitude, first.longitude);
        _updateLiveBatch(d);
    } else {
        _initMap(d.latitude, d.longitude);
        _updateLive(d);
    }

    _liveTimer = setInterval(_livePoll, 2000);
    _requestBrowserGPS();
}

/* ============================================================
   LIVE POLLING
============================================================ */
async function _livePoll() {
    try {
        var url = '/api/emergency/active';
        if (_alertId) url += '?alert_id=' + encodeURIComponent(_alertId);
        var r = await fetch(url);
        if (!r.ok) return;
        var d = await r.json();
        if (!d.active) {
            clearInterval(_liveTimer); _liveTimer = null;
            _sosEnded = true;
            _showEndedOverlay(d);
            return;
        }
        if (d.batch || _isBatch) {
            _isBatch = true;
            _updateLiveBatch(d);
        } else {
            _updateLive(d);
        }
    } catch (e) {}
}

function _updateLive(d) {
    // --- Map marker ---
    if (_map && typeof d.latitude === 'number' && typeof d.longitude === 'number') {
        var ll = L.latLng(d.latitude, d.longitude);
        if (!_marker) {
            _marker = L.circleMarker(ll, {
                radius: 12, color: '#e82222', weight: 3,
                fillColor: '#ff4444', fillOpacity: 0.9
            }).addTo(_map).bindTooltip('Victim', { permanent: false, direction: 'top' });
        } else {
            _smoothMove(_marker, ll);
        }
    }

    // --- Chips ---
    var sat  = d.satellite_count ?? 0;
    var csq  = d.gsm_signal_csq ?? -1;
    var batt = d.battery_percent ?? 0;
    var comm = d.comm_mode === 'GSM_FALLBACK' ? 'GSM' : 'LoRa';
    var upd  = d.last_update ? _relTime(d.last_update) : '';

    _setText('emChipSat',    'Sat: ' + sat);
    _setText('emChipGSM',    'GSM: ' + (csq >= 0 && csq !== 99 ? csq : 'N/A'));
    _setText('emChipBatt',   batt + '%');
    _setText('emChipComm',   comm);
    _setText('emChipUpdate', upd);

    _chipClass('emChipSat',  sat  >= 4  ? 'em-chip-ok' : sat  > 0  ? 'em-chip-warn' : 'em-chip-error');
    _chipClass('emChipBatt', batt >= 40 ? 'em-chip-ok' : batt > 15 ? 'em-chip-warn' : 'em-chip-error');
    _chipClass('emChipComm', comm === 'LoRa' ? 'em-chip-ok' : 'em-chip-warn');

    // --- State badge ---
    var state = d.emergency_state || 'SOS_TRIGGERED';
    _emergencyState = state;
    _updateStateBadge(state);

    // --- Hotline tracker ---
    _updateHotlineTracker(d);

    // --- Escalation banner ---
    var el = d.escalation_level ?? 0;
    if (el > 0 && !d.escalation_locked) {
        var declined = (d.declined_responders || []).map(function(x) { return x.name; }).join(', ');
        _setText('emEscalationText', 'Escalation level ' + el + '. Previously declined: ' + (declined || 'none'));
        _show('emEscalationBanner');
    }

    // --- Responded state ---
    if (d.emergency_responding || d.escalation_locked) {
        var name = d.responder_name || (d.assigned_responder && d.assigned_responder.name) || 'Emergency team';
        _showResponded(name);
        _hide('emActionArea');
    }

    if (d.responder_name) {
        _setText('emHotlineLabel', 'Responding: ' + d.responder_name);
    } else if (el > 0) {
        _setText('emHotlineLabel', 'Escalation lvl ' + el);
    } else {
        _setText('emHotlineLabel', '');
    }

    // Update hotline name if received from API
    if (!_hotlineName && d.notified_hotline_name) {
        _hotlineName = d.notified_hotline_name;
        _updateHotlineIdentity();
    }
}

/* ============================================================
   BATCH / MULTI-DEVICE UPDATE
============================================================ */
var _batchColors = ['#e82222','#2196F3','#FF9800','#4CAF50','#9C27B0','#00BCD4','#FF5722','#795548'];

function _getDeviceColor(deviceId) {
    if (!_deviceColors[deviceId]) {
        var idx = Object.keys(_deviceColors).length % _batchColors.length;
        _deviceColors[deviceId] = _batchColors[idx];
    }
    return _deviceColors[deviceId];
}

function _updateLiveBatch(d) {
    var devices = d.devices || [];
    var newIds  = d.device_ids || devices.map(function(v) { return v.device_id; });

    // Detect newly added devices
    var hadNew = false;
    newIds.forEach(function(id) {
        if (_deviceIds.indexOf(id) === -1) {
            _deviceIds.push(id);
            hadNew = true;
        }
    });

    // Update header count
    _setText('emDeviceLabel', _deviceIds.length + ' SOS Device' + (_deviceIds.length > 1 ? 's' : ''));

    // Update each device marker
    var bounds = [];
    devices.forEach(function(dev) {
        var devId = dev.device_id;
        var lat = dev.latitude;
        var lng = dev.longitude;
        if (!lat || !lng) return;

        var ll = L.latLng(lat, lng);
        bounds.push(ll);
        var color = _getDeviceColor(devId);

        if (!_victimMarkers[devId]) {
            // Create new marker
            _victimMarkers[devId] = L.circleMarker(ll, {
                radius: 12, color: color, weight: 3,
                fillColor: color, fillOpacity: 0.85
            }).addTo(_map).bindTooltip(devId, { permanent: true, direction: 'top', className: 'em-device-tooltip' });
        } else {
            _smoothMove(_victimMarkers[devId], ll);
        }
    });

    // Fit map to show all markers (only when new device added)
    if (hadNew && bounds.length > 0) {
        if (_myMarker) bounds.push(_myMarker.getLatLng());
        _map.fitBounds(L.latLngBounds(bounds).pad(0.3));
    }

    // Rebuild device list panel
    _buildDeviceListPanel(devices);

    // Chips — show summary of worst-case stats
    var minBatt = 100, minSat = 99, latestUpdate = '';
    devices.forEach(function(dev) {
        var bp = dev.battery_percent ?? 100;
        var sc = dev.satellite_count ?? 0;
        if (bp < minBatt) minBatt = bp;
        if (sc < minSat) minSat = sc;
        if (dev.last_update) latestUpdate = dev.last_update;
    });
    _setText('emChipSat',    'Sat: ' + (minSat < 99 ? minSat : '—'));
    _setText('emChipBatt',   minBatt + '%');
    _setText('emChipUpdate', latestUpdate ? _relTime(latestUpdate) : '—');
    _chipClass('emChipSat',  minSat >= 4 ? 'em-chip-ok' : minSat > 0 ? 'em-chip-warn' : 'em-chip-error');
    _chipClass('emChipBatt', minBatt >= 40 ? 'em-chip-ok' : minBatt > 15 ? 'em-chip-warn' : 'em-chip-error');

    // State & tracker
    var state = d.emergency_state || 'SOS_TRIGGERED';
    _emergencyState = state;
    _updateStateBadge(state);
    _updateHotlineTracker(d);

    if (d.emergency_responding || d.escalation_locked) {
        var who = d.responder_name || (d.assigned_responder && d.assigned_responder.name) || 'Emergency team';
        _showResponded(who);
        _hide('emActionArea');
    }
    if (!_hotlineName && d.notified_hotline_name) {
        _hotlineName = d.notified_hotline_name;
        _updateHotlineIdentity();
    }
}

/* ── Device List Panel (batch) ───────────────────── */
function _buildDeviceListPanel(devices) {
    var panel = document.getElementById('emDeviceListPanel');
    if (!panel) return;
    if (!devices || devices.length === 0) {
        panel.style.display = 'none';
        return;
    }
    panel.style.display = 'block';

    var html = '<div class="em-devlist-title">🚨 SOS Devices (' + devices.length + ')</div>';
    devices.forEach(function(dev) {
        var color = _getDeviceColor(dev.device_id);
        var batt = (dev.battery_percent != null) ? dev.battery_percent + '%' : '—';
        var sat  = (dev.satellite_count != null) ? dev.satellite_count : '—';
        var upd  = dev.last_update ? _relTime(dev.last_update) : '—';
        html += '<div class="em-devlist-item" onclick="_focusDevice(\'' + dev.device_id + '\')">';
        html += '  <span class="em-devlist-dot" style="background:' + color + '"></span>';
        html += '  <span class="em-devlist-id">' + _esc(dev.device_id) + '</span>';
        html += '  <span class="em-devlist-stat">🔋' + batt + ' 🛰️' + sat + ' ' + upd + '</span>';
        html += '</div>';
    });
    panel.innerHTML = html;
}

function _focusDevice(deviceId) {
    var m = _victimMarkers[deviceId];
    if (m && _map) {
        _map.setView(m.getLatLng(), 16);
        m.openTooltip();
    }
}

/* ============================================================
   STATE BADGE
============================================================ */
function _updateStateBadge(state) {
    var badge = document.getElementById('emStateBadge');
    var text  = document.getElementById('emStateText');
    if (!badge || !text) return;

    var labels = {
        'SOS_TRIGGERED':   'SOS Triggered',
        'HOTLINE_PENDING': 'Waiting for Hotline',
        'RESPONDING':      'Responder En Route',
        'RESOLVED':        'Resolved',
        'FALSE_ALARM':     'False Alarm'
    };

    text.textContent = labels[state] || state;

    badge.className = 'em-state-badge';
    if (state === 'RESPONDING' || state === 'RESOLVED') badge.classList.add('em-state-green');
    else if (state === 'HOTLINE_PENDING') badge.classList.add('em-state-yellow');
    else if (state === 'FALSE_ALARM') badge.classList.add('em-state-gray');
    else badge.classList.add('em-state-red');
}

/* ============================================================
   HOTLINE TRACKER (Part 4)
============================================================ */
function _updateHotlineTracker(d) {
    var wrap = document.getElementById('emHotlineTracker');
    var list = document.getElementById('emHotlineList');
    if (!wrap || !list) return;

    var declined = d.declined_responders || [];
    var current  = d.notified_hotline_name || '';
    var responding = d.responder_name || (d.assigned_responder && d.assigned_responder.name) || '';

    if (declined.length === 0 && !current && !responding) {
        wrap.style.display = 'none';
        return;
    }

    wrap.style.display = 'block';
    var html = '';

    // Show declined hotlines
    declined.forEach(function(r) {
        html += '<div class="em-ht-item em-ht-declined">';
        html += '<span class="em-ht-icon">&#10007;</span>';
        html += '<span class="em-ht-name">' + _esc(r.name || 'Unknown') + '</span>';
        html += '<span class="em-ht-status">DECLINED</span>';
        html += '</div>';
    });

    // Current notified hotline (waiting)
    if (current && !responding) {
        html += '<div class="em-ht-item em-ht-pending">';
        html += '<span class="em-ht-icon">&#9203;</span>';
        html += '<span class="em-ht-name">' + _esc(current) + '</span>';
        html += '<span class="em-ht-status">NOTIFIED</span>';
        html += '</div>';
    }

    // Responding hotline
    if (responding) {
        html += '<div class="em-ht-item em-ht-responding">';
        html += '<span class="em-ht-icon">&#9989;</span>';
        html += '<span class="em-ht-name">' + _esc(responding) + '</span>';
        html += '<span class="em-ht-status">RESPONDING</span>';
        html += '</div>';
    }

    list.innerHTML = html;
}

function _esc(s) {
    var d = document.createElement('div');
    d.textContent = s;
    return d.innerHTML;
}

/* ============================================================
   HOTLINE IDENTITY DISPLAY
============================================================ */
function _updateHotlineIdentity() {
    var el = document.getElementById('emHotlineIdentity');
    if (!el) return;
    el.textContent = _hotlineName ? _hotlineName : 'Emergency Responder';
}

/* ============================================================
   MAP
============================================================ */
function _initMap(lat, lng) {
    if (_map) return;
    var center = (lat && lng) ? [lat, lng] : [13.7565, 121.0583];
    _map = L.map('emMap', { zoomControl: true }).setView(center, 15);
    L.tileLayer('https://{s}.tile.openstreetmap.org/{z}/{x}/{y}.png', {
        maxZoom: 19, attribution: 'OSM'
    }).addTo(_map);
}

function emCenterMap() {
    if (!_map) return;
    if (_isBatch) {
        var markers = Object.values(_victimMarkers);
        if (markers.length > 0) {
            var group = L.featureGroup(markers);
            _map.fitBounds(group.getBounds().pad(0.3));
        }
    } else if (_marker) {
        _map.setView(_marker.getLatLng(), 15);
    }
}

/* ============================================================
   BROWSER GPS (responder location)
============================================================ */
function _requestBrowserGPS() {
    if (!navigator.geolocation) return;
    if (!window.isSecureContext) {
        _showGPSBanner('GPS blocked: access via localhost or HTTPS.');
        return;
    }

    navigator.geolocation.watchPosition(
        function(pos) {
            var ll = L.latLng(pos.coords.latitude, pos.coords.longitude);
            var accuracy = pos.coords.accuracy;
            _hideGPSBanner();

            if (_map) {
                if (!_myMarker) {
                    _myMarker = L.circleMarker(ll, {
                        radius: 10, color: '#2196F3', weight: 3,
                        fillColor: '#42A5F5', fillOpacity: 0.85
                    }).addTo(_map).bindTooltip('You (Responder)', { permanent: false, direction: 'top' });

                    _myMarker._accCircle = L.circle(ll, {
                        radius: accuracy, color: '#2196F3',
                        fillColor: '#2196F3', fillOpacity: 0.08, weight: 1
                    }).addTo(_map);

                    if (_marker) {
                        _map.fitBounds(L.featureGroup([_marker, _myMarker]).getBounds().pad(0.3));
                    }
                } else {
                    _myMarker.setLatLng(ll);
                    if (_myMarker._accCircle) {
                        _myMarker._accCircle.setLatLng(ll);
                        _myMarker._accCircle.setRadius(accuracy);
                    }
                }
            }
        },
        function(err) {
            if (err.code === 1) _showGPSBanner('GPS permission denied.');
            else if (err.code === 2) _showGPSBanner('GPS unavailable.');
        },
        { enableHighAccuracy: true, maximumAge: 5000, timeout: 15000 }
    );
}

function _showGPSBanner(msg) {
    var el = document.getElementById('emGPSBanner');
    if (!el) {
        el = document.createElement('div');
        el.id = 'emGPSBanner';
        el.style.cssText = 'position:fixed;top:0;left:0;right:0;z-index:9999;background:#FF9800;color:#000;text-align:center;padding:10px 16px;font-size:14px;font-weight:600;';
        document.body.appendChild(el);
    }
    el.textContent = msg;
    el.style.display = 'block';
}
function _hideGPSBanner() {
    var el = document.getElementById('emGPSBanner');
    if (el) el.style.display = 'none';
}

/* ============================================================
   SMOOTH MARKER MOVE (per-marker animation state)
============================================================ */
function _smoothMove(marker, to) {
    var from = marker.getLatLng();
    if (from.distanceTo(to) < 1) return;
    if (marker._animFrame) cancelAnimationFrame(marker._animFrame);
    var animFrom = from, animStart = null;
    function step(ts) {
        if (!animStart) animStart = ts;
        var t  = Math.min((ts - animStart) / 600, 1);
        var ea = t < 0.5 ? 2 * t * t : -1 + (4 - 2 * t) * t;
        marker.setLatLng([
            animFrom.lat + (to.lat - animFrom.lat) * ea,
            animFrom.lng + (to.lng - animFrom.lng) * ea
        ]);
        if (t < 1) marker._animFrame = requestAnimationFrame(step);
    }
    marker._animFrame = requestAnimationFrame(step);
}

/* ============================================================
   RESPOND
============================================================ */
async function emRespond() {
    if (_responded || _declined || _sosEnded) return;
    var name = _hotlineName || 'Emergency Responder';
    document.getElementById('btnRespond').disabled = true;
    document.getElementById('btnDecline').disabled = true;
    try {
        var r = await fetch('/api/sos/' + _alertId + '/responding', {
            method: 'POST',
            headers: { 'Content-Type': 'application/json' },
            body: JSON.stringify({ responder_name: name })
        });
        var d = await r.json();
        _responded = true;
        _showResponded(d.already_set ? (d.assigned_to || name) : name);
        _hide('emActionArea');
    } catch (e) {
        document.getElementById('btnRespond').disabled = false;
        document.getElementById('btnDecline').disabled = false;
    }
}

/* ============================================================
   CANNOT RESPOND / DECLINE
============================================================ */
function emDecline() {
    if (_responded || _declined || _sosEnded) return;
    _show('declineModal');
}
function emCloseDecline() { _hide('declineModal'); }

async function emConfirmDecline() {
    _hide('declineModal');
    var name = _hotlineName || 'Hotline';
    document.getElementById('btnRespond').disabled = true;
    document.getElementById('btnDecline').disabled = true;
    try {
        var r = await fetch('/api/sos/' + _alertId + '/decline', {
            method: 'POST',
            headers: { 'Content-Type': 'application/json' },
            body: JSON.stringify({ responder_name: name, responder_phone: '' })
        });
        var d = await r.json();
        _declined = true;

        _show('emEscalationBanner');
        if (d.no_more_responders || !d.next_responder) {
            _setText('emEscalationText', 'No more available responders. Please contact emergency services directly.');
        } else {
            _setText('emEscalationText',
                'Escalated to level ' + d.escalation_level + '. Next: ' + (d.next_responder ? d.next_responder.name : ''));
        }
        _hide('emActionArea');
    } catch (e) {
        document.getElementById('btnRespond').disabled = false;
        document.getElementById('btnDecline').disabled = false;
    }
}

/* ============================================================
   VICTIM SAVED (Part 6)
============================================================ */
function emVictimSaved() {
    if (_sosEnded) return;
    _show('savedModal');
}
function emCloseSaved() { _hide('savedModal'); }

async function emConfirmSaved() {
    _hide('savedModal');
    var name = _hotlineName || 'Emergency Team';
    var btn = document.getElementById('btnVictimSaved');
    if (btn) btn.disabled = true;

    try {
        var r = await fetch('/api/sos/' + _alertId + '/victim-saved', {
            method: 'POST',
            headers: { 'Content-Type': 'application/json' },
            body: JSON.stringify({ responder_name: name })
        });
        var d = await r.json();

        if (d.success) {
            clearInterval(_liveTimer); _liveTimer = null;
            _sosEnded = true;
            _showEndedOverlay({
                resolution_type: 'victim_saved',
                resolved_by: d.resolved_by,
                resolution_time_minutes: d.resolution_time_minutes
            });
        } else {
            if (btn) btn.disabled = false;
            alert(d.error || 'Failed to save. Try again.');
        }
    } catch (e) {
        if (btn) btn.disabled = false;
        alert('Network error. Try again.');
    }
}

/* ============================================================
   ENDED OVERLAY
============================================================ */
function _showEndedOverlay(d) {
    _show('sosEndedOverlay');
    _hide('emActionArea');
    _hide('emRespondedBar');

    d = d || {};
    var title = 'Emergency Ended';
    var sub   = 'The SOS has been deactivated. No further action needed.';

    if (d.resolution_type === 'victim_saved') {
        title = 'Victim Saved';
        sub   = 'The emergency has been resolved.';
        if (d.resolved_by) sub += ' Resolved by: ' + d.resolved_by + '.';
        if (d.resolution_time_minutes !== undefined) {
            sub += ' Response time: ' + d.resolution_time_minutes + ' minutes.';
        }
    } else if (d.false_alarm) {
        title = 'False Alarm';
        sub   = 'This emergency was marked as a false alarm.';
    }

    _setText('emEndedTitle', title);
    _setText('emEndedSub', sub);
}

function _showResponded(name) {
    _setText('emRespondedText', name + ' is responding.');
    var bar = document.getElementById('emRespondedBar');
    if (bar) { bar.classList.remove('hidden'); bar.style.display = ''; }
}

/* ============================================================
   SHARED UTILITIES
============================================================ */
function _relTime(isoStr) {
    try {
        var diff = Math.round((Date.now() - new Date(isoStr).getTime()) / 1000);
        if (diff < 5)  return 'just now';
        if (diff < 60) return diff + 's ago';
        return Math.round(diff / 60) + 'm ago';
    } catch (e) { return ''; }
}

function _show(id) {
    var el = document.getElementById(id);
    if (el) el.classList.remove('hidden');
}
function _hide(id) {
    var el = document.getElementById(id);
    if (el) el.classList.add('hidden');
}
function _setText(id, text) {
    var el = document.getElementById(id);
    if (el) el.textContent = text;
}
function _chipClass(id, cls) {
    var el = document.getElementById(id);
    if (!el) return;
    el.classList.remove('em-chip-ok', 'em-chip-warn', 'em-chip-error');
    if (cls) el.classList.add(cls);
}
