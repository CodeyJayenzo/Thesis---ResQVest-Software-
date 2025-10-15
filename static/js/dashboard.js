// Ensure Google Maps loads properly
let map;
let mapInitialized = false;

// Define global callback for Google Maps API BEFORE anything else
window.initMap = function() {
    console.log('[MAP] Initializing Google Maps...');
    const mapEl = document.getElementById('map');
    if(!mapEl) {
        console.error('[MAP] Map element not found!');
        return;
    }
    
    try {
        map = new google.maps.Map(mapEl, {
            center: {lat: 14.5995, lng: 120.9842},
            zoom: 11,
            gestureHandling: 'greedy',
            streetViewControl: false,
            fullscreenControl: false,
            mapTypeControl: false,
            styles: [
                {
                    "featureType": "all",
                    "elementType": "geometry",
                    "stylers": [{"color": "#1e1e1e"}]
                },
                {
                    "featureType": "all",
                    "elementType": "labels.text.stroke",
                    "stylers": [{"color": "#242f3e"}]
                },
                {
                    "featureType": "all",
                    "elementType": "labels.text.fill",
                    "stylers": [{"color": "#9dffb6"}]
                },
                {
                    "featureType": "water",
                    "elementType": "geometry",
                    "stylers": [{"color": "#17263c"}]
                }
            ]
        });
        
        mapInitialized = true;
        console.log('[MAP] ✓ Google Maps initialized successfully');
        
        // Set up map event listeners for geofence creation
        if(APP_ROLE === 'admin'){
            map.addListener('click', onMapClick);
            map.addListener('mousemove', onMapMove);
            console.log('[MAP] ✓ Admin controls enabled');
        }
        
        // Load devices after map initializes
        if(typeof loadDevices === 'function') {
            console.log('[MAP] Loading devices...');
            loadDevices();
        }
        
        // Start telemetry polling
        if(typeof startTelemetryPolling === 'function') {
            console.log('[MAP] Starting telemetry polling...');
            setTimeout(() => {
                startTelemetryPolling();
            }, 1000);
        }
        
    } catch(error) {
        console.error('[MAP] ✗ Error initializing map:', error);
    }
};

(function dropdownMenus(){
    const triggers = document.querySelectorAll('.nav-trigger');
    const closeAll = () => {
        document.querySelectorAll('.dropdown.open').forEach(d=>d.classList.remove('open'));
        triggers.forEach(t=>t.classList.remove('active'));
    };
    triggers.forEach(btn=>{
        btn.addEventListener('click', e=>{
            e.stopPropagation();
            const id = btn.getAttribute('data-menu');
            const menu = document.getElementById(id);
            const isOpen = menu.classList.contains('open');
            closeAll();
            if (!isOpen) {
                menu.classList.add('open');
                btn.classList.add('active');
            }
        });
    });
    document.addEventListener('click', closeAll);
    document.addEventListener('keydown', e=>{
        if (e.key === 'Escape') closeAll();
    });

    // Actions
    document.addEventListener('click', e=>{
        const btn = e.target.closest('.dropdown button');
        if (!btn) return;
        const action = btn.getAttribute('data-action');
        switch(action){
            case 'logout':
                window.location.href = '/logout';
                break;
            case 'management':
                window.location.href = '/management';
                break;
            case 'add-account':
                window.location.href = '/auth?form=signup';
                break;
            case 'make-circle':
                console.log('Make circle geofence');
                break;
            case 'make-box':
                console.log('Make box geofence');
                break;
            case 'select-geofence':
                console.log('Select geofence');
                break;
            case 'delete-geofence':
                console.log('Delete geofence');
                break;
            case 'hotlines':
                window.location.href = '/hotlines';
                break;
        }
        closeAll();
    });
})();

async function loadProfile() {
    try {
        const r = await fetch('/api/profile');
        const j = await r.json();
        if (!j.success) return;
        const u = j.user;
        document.getElementById('pf-email').value = u.email || '';
        document.getElementById('pf-name').value = u.name || '';
        document.getElementById('pf-phone').value = u.phone || '';
        if (u.birthday) document.getElementById('pf-birthday').value = u.birthday;
        const avatar = document.getElementById('profileAvatar');
        if (u.profile_image_data) {
            avatar.src = u.profile_image_data;
        } else {
            avatar.src = '/static/img/default_avatar.png';
        }
        document.getElementById('profileLabel').textContent = u.name || u.email;
    } catch {}
}

(function profileModalLogic(){
    const trigger = document.getElementById('profileTrigger');
    const modal = document.getElementById('profileModal');
    const cancelBtn = document.getElementById('pf-cancel');
    const form = document.getElementById('profileForm');

    if (!trigger || !modal) return;

    function hideModal() {
        modal.classList.remove('show');
        setTimeout(()=>modal.classList.add('hidden'), 200);
    }
    function showModal() {
        modal.classList.remove('hidden');
        requestAnimationFrame(()=>modal.classList.add('show'));
    }

    trigger.addEventListener('click', () => {
        if (modal.classList.contains('show')) {
            hideModal();
        } else {
            showModal();
        }
    });

    cancelBtn.addEventListener('click', hideModal);

    document.addEventListener('click', (e)=>{
        if (modal.classList.contains('show') &&
            !modal.contains(e.target) &&
            !trigger.contains(e.target)) {
            hideModal();
        }
    });

    document.addEventListener('keydown', (e)=>{
        if (e.key === 'Escape' && modal.classList.contains('show')) hideModal();
    });

    form.addEventListener('submit', async (e)=>{
        e.preventDefault();
        const fd = new FormData(form);
        try {
            const r = await fetch('/api/profile', { method:'POST', body: fd });
            const j = await r.json();
            if (j.success) {
                hideModal();
                loadProfile();
            } else {
                alert(j.error || 'Update failed');
            }
        } catch {
            alert('Network error');
        }
    });
})();

// Finally call loadProfile so avatar/name populate
loadProfile();

// ---------------- Geofence (clean, single implementation) ----------------
let createMode = null;
let isDrawingCircle = false;
let circleDraft = null;
let circleCenter = null;

let isDrawingRect = false;
let rectDraft = null;
let rectStart = null;

let geofenceShapes = [];

function updateCreationUI(){
    ['btn-make-circle','btn-make-box','btn-select-geofence'].forEach(id=>{
        const b = document.getElementById(id);
        if (b) b.classList.remove('active');
    });
    if (createMode === 'circle') document.getElementById('btn-make-circle')?.classList.add('active');
    if (createMode === 'rectangle') document.getElementById('btn-make-box')?.classList.add('active');
    if (createMode === 'select') document.getElementById('btn-select-geofence')?.classList.add('active');
}

function applyCursor(){
    if(!map) return;
    if (isDrawingCircle || isDrawingRect || createMode === 'circle' || createMode === 'rectangle')
        map.setOptions({ draggableCursor:'crosshair' });
    else if (createMode === 'select')
        map.setOptions({ draggableCursor:'pointer' });
    else
        map.setOptions({ draggableCursor:null });
}

function setCreateMode(mode){
    const same = (createMode === mode);
    if (same){
        createMode = null;
        cancelDrafts();
    } else {
        createMode = mode;
        cancelDrafts();
    }
    updateCreationUI();
    applyCursor();
}

function cancelDrafts(){
    if (circleDraft){ circleDraft.setMap(null); }
    if (rectDraft){ rectDraft.setMap(null); }
    circleDraft = null;
    circleCenter = null;
    isDrawingCircle = false;
    rectDraft = null;
    rectStart = null;
    isDrawingRect = false;
}

function attachSelection(shape, type){
    const entry = {
        shape,
        type,
        selected:false,
        baseStroke: (type==='circle') ? '#4CAF50' : '#2196F3',
        baseFill: (type==='circle') ? '#4CAF50' : '#2196F3'
    };
    geofenceShapes.push(entry);
    shape.addListener('click', (ev)=>{
        if (createMode !== 'select') return;
        if (ev.domEvent) ev.domEvent.stopPropagation();
        entry.selected = !entry.selected;
        if (entry.selected){
            shape.setOptions({
                strokeColor:'#FFEB3B',
                strokeWeight:3,
                fillOpacity: (type==='circle'?0.35:0.30)
            });
        } else {
            shape.setOptions({
                strokeColor:entry.baseStroke,
                strokeWeight:2,
                fillColor:entry.baseFill,
                fillOpacity:(type==='circle'?0.20:0.15)
            });
        }
    });
}

function handleCircleClick(latLng){
    if (!isDrawingCircle){
        cancelDrafts();
        circleCenter = latLng;
        circleDraft = new google.maps.Circle({
            map,
            center: circleCenter,
            radius: 1,
            strokeColor:'#FF9800',
            strokeWeight:2,
            fillColor:'#FF9800',
            fillOpacity:0.15,
            clickable:false
        });
        isDrawingCircle = true;
        return;
    }
    finalizeCircle();
}

function finalizeCircle(){
    if (!circleDraft) return;
    circleDraft.setOptions({
        strokeColor:'#4CAF50',
        fillColor:'#4CAF50',
        fillOpacity:0.20,
        strokeWeight:2,
        draggable:true,
        editable:true,
        clickable:true
    });
    attachSelection(circleDraft,'circle');
    circleDraft = null;
    circleCenter = null;
    isDrawingCircle = false;
}

function handleRectClick(latLng){
    if (!isDrawingRect){
        cancelDrafts();
        rectStart = latLng;
        rectDraft = new google.maps.Rectangle({
            map,
            strokeColor:'#FF5722',
            strokeWeight:2,
            fillColor:'#FF5722',
            fillOpacity:0.15,
            clickable:false
        });
        rectDraft.setBounds(new google.maps.LatLngBounds(latLng, latLng));
        isDrawingRect = true;
        return;
    }
    finalizeRectangle();
}

function finalizeRectangle(){
    if (!rectDraft) return;
    rectDraft.setOptions({
        strokeColor:'#2196F3',
        fillColor:'#2196F3',
        fillOpacity:0.15,
        draggable:true,
        editable:true,
        clickable:true
    });
    attachSelection(rectDraft,'rectangle');
    rectDraft = null;
    rectStart = null;
    isDrawingRect = false;
}

function onMapClick(e){
    if (createMode === 'circle') handleCircleClick(e.latLng);
    else if (createMode === 'rectangle') handleRectClick(e.latLng);
}

function onMapMove(e){
    if (isDrawingCircle && circleDraft && circleCenter){
        const dist = google.maps.geometry.spherical.computeDistanceBetween(circleCenter, e.latLng);
        circleDraft.setRadius(Math.max(dist,1));
    }
    if (isDrawingRect && rectDraft && rectStart){
        const ne = new google.maps.LatLng(
            Math.max(rectStart.lat(), e.latLng.lat()),
            Math.max(rectStart.lng(), e.latLng.lng())
        );
        const sw = new google.maps.LatLng(
            Math.min(rectStart.lat(), e.latLng.lat()),
            Math.min(rectStart.lng(), e.latLng.lng())
        );
        rectDraft.setBounds(new google.maps.LatLngBounds(sw, ne));
    }
}

function deleteSelectedShapes(){
    geofenceShapes = geofenceShapes.filter(entry=>{
        if (entry.selected){
            entry.shape.setMap(null);
            return false;
        }
        return true;
    });
}

document.addEventListener('click',(e)=>{
    const btn = e.target.closest('[data-action]');
    if (!btn) return;
    switch(btn.getAttribute('data-action')){
        case 'make-circle':
            setCreateMode('circle');
            break;
        case 'make-box':
            setCreateMode('rectangle');
            break;
        case 'select-geofence':
            setCreateMode('select');
            cancelDrafts();
            break;
        case 'delete-geofence':
            deleteSelectedShapes();
            break;
        case 'hotlines':
            window.location.href = '/hotlines';
            break;
    }
});

document.addEventListener('keydown',(e)=>{
    if (e.key === 'Escape'){
        cancelDrafts();
        createMode = null;
        updateCreationUI();
        applyCursor();
    }
});

// ============ Device Management with Key Support ============
(function(){
    if(APP_ROLE !== 'admin'){
        // Read-only device list loader
        window.loadDevices = async function(){
            const list = document.getElementById('deviceList');
            if(!list) return;
            list.innerHTML = '<div style="opacity:.6;padding:8px;">Loading...</div>';
            try{
                const r = await fetch('/api/devices');
                const j = await r.json();
                if(!j.success){ list.textContent=j.error||'Error'; return; }
                if(!j.devices.length){ list.textContent='No devices'; return; }
                list.innerHTML='';
                j.devices.forEach(d=>{
                    const row = document.createElement('div');
                    row.className='device-row readonly';
                    row.setAttribute('data-device-id', d.device_id);
                    row.innerHTML = `
                        <span class="status-dot offline"></span>
                        <strong>${d.device_id||'ID'}</strong>
                        <br><span class="t">${d.type||''}</span>
                    `;
                    list.appendChild(row);
                });
            }catch{ list.textContent='Load failed'; }
        };
        return;
    }
    
    // Admin device management
    const addBtn = document.getElementById('addDeviceBtn');
    const formWrap = document.getElementById('deviceFormWrap');
    const form = document.getElementById('deviceForm');
    const cancelBtn = document.getElementById('dev-cancel');
    const msgEl = document.getElementById('dev-msg');
    
    addBtn?.addEventListener('click', () => {
        formWrap.classList.toggle('hidden');
        if (!formWrap.classList.contains('hidden')) {
            document.getElementById('dev-type').focus();
        }
    });
    
    cancelBtn?.addEventListener('click', () => {
        formWrap.classList.add('hidden');
        form.reset();
        msgEl.textContent = '';
    });
    
    // Handle device form submission with key
    form?.addEventListener('submit', async (e) => {
        e.preventDefault();
        msgEl.textContent = '';
        msgEl.style.color = '#f07d7d';
        
        const formData = new FormData(form);
        const data = {
            type: formData.get('type'),
            device_id: formData.get('device_id'),
            device_key: formData.get('device_key')
        };
        
        if (!data.type || !data.device_id || !data.device_key) {
            msgEl.textContent = 'All fields required';
            return;
        }
        
        try {
            msgEl.textContent = 'Adding device...';
            const response = await fetch('/api/devices', {
                method: 'POST',
                headers: { 'Content-Type': 'application/json' },
                body: JSON.stringify(data)
            });
            
            const result = await response.json();
            if (result.success) {
                msgEl.style.color = '#66FF99';
                msgEl.textContent = 'Device added successfully!';
                form.reset();
                setTimeout(() => {
                    formWrap.classList.add('hidden');
                    msgEl.textContent = '';
                    msgEl.style.color = '';
                }, 1500);
                loadDevices();
            } else {
                msgEl.textContent = result.error || 'Failed to add device';
            }
        } catch (error) {
            msgEl.textContent = 'Network error. Please try again.';
        }
    });
    
    // Load devices with telemetry display
    window.loadDevices = async function(){
        const list = document.getElementById('deviceList');
        if(!list) return;
        list.innerHTML = '<div style="opacity:.6;padding:8px;">Loading...</div>';
        try{
            const r = await fetch('/api/devices');
            const j = await r.json();
            if(!j.success){ 
                list.textContent = j.error || 'Error loading devices'; 
                return; 
            }
            if(!j.devices.length){ 
                list.textContent = 'No devices found'; 
                return; 
            }
            list.innerHTML='';
            j.devices.forEach(d=>{
                const row = document.createElement('div');
                row.className='device-item';
                row.setAttribute('data-device-id', d.device_id);
                row.innerHTML = `
                    <div class="device-header">
                        <span class="status-dot offline"></span>
                        <strong>${d.device_id || 'Unknown ID'}</strong>
                    </div>
                    <div class="device-info">
                        <div class="type-badge ${d.type}">${d.type || 'Unknown'}</div>
                        <div class="telemetry-data">
                            <div class="telem-item">
                                <span class="telem-label">GPS:</span>
                                <span class="telem-value gps-value">—</span>
                            </div>
                            <div class="telem-item">
                                <span class="telem-label">Battery:</span>
                                <span class="telem-value battery-value">—</span>
                            </div>
                            <div class="telem-item">
                                <span class="telem-label">SOS:</span>
                                <span class="telem-value sos-value">—</span>
                            </div>
                        </div>
                    </div>
                    <div class="actions">
                        <button class="view-device" data-id="${d.device_id}" title="View on map">📍</button>
                        <button class="delete-device" data-id="${d.device_id}" title="Delete">🗑️</button>
                    </div>
                `;
                list.appendChild(row);
            });
            
            // Add event listeners
            list.querySelectorAll('.view-device').forEach(btn => {
                btn.addEventListener('click', (e) => {
                    const deviceId = e.target.getAttribute('data-id');
                    focusDeviceOnMap(deviceId);
                });
            });
            
            // Update the delete device function
            list.querySelectorAll('.delete-device').forEach(btn => {
                btn.addEventListener('click', async (e) => {
                    const deviceId = e.target.getAttribute('data-id');
                    if (confirm(`Delete device ${deviceId}?`)) {
                        try {
                            console.log(`[DELETE] Attempting to delete: ${deviceId}`);
                            const response = await fetch(`/api/devices/${deviceId}`, {
                                method: 'DELETE'
                            });
                            const result = await response.json();
                            
                            if (result.success) {
                                console.log(`[DELETE] ✓ Device deleted: ${deviceId}`);
                                // Remove marker from map
                                if (window.deviceMarkers && window.deviceMarkers[deviceId]) {
                                    window.deviceMarkers[deviceId].setMap(null);
                                    delete window.deviceMarkers[deviceId];
                                }
                                loadDevices();
                            } else {
                                console.error(`[DELETE] ✗ Failed: ${result.error}`);
                                alert(result.error || 'Failed to delete device');
                            }
                        } catch (error) {
                            console.error('[DELETE] ✗ Network error:', error);
                            alert('Network error. Please try again.');
                        }
                    }
                });
            });
        }catch{ 
            list.textContent='Failed to load devices'; 
        }
    };
})();

// ============ Telemetry Polling and Display ============
let telemetryInterval = null;

window.startTelemetryPolling = function() {
    // Poll every 5 seconds
    telemetryInterval = setInterval(updateTelemetryData, 5000);
    // Initial load
    updateTelemetryData();
};

async function updateTelemetryData() {
    try {
        const response = await fetch('/api/telemetry');
        const result = await response.json();
        
        if (result.success && result.telemetry) {
            result.telemetry.forEach(telem => {
                updateDeviceDisplay(telem.device_id, telem.data);
                updateDeviceMarker(telem.device_id, telem.data);
            });
        }
    } catch (error) {
        console.error('Failed to fetch telemetry:', error);
    }
}

function updateDeviceDisplay(deviceId, data) {
    const deviceRow = document.querySelector(`[data-device-id="${deviceId}"]`);
    if (!deviceRow) return;
    
    // Update GPS
    const gpsEl = deviceRow.querySelector('.gps-value');
    if (gpsEl && data.gps) {
        const lat = parseFloat(data.gps.latitude);
        const lng = parseFloat(data.gps.longitude);
        if (!isNaN(lat) && !isNaN(lng)) {
            gpsEl.textContent = `${lat.toFixed(4)}, ${lng.toFixed(4)}`;
            gpsEl.style.color = '#4CAF50';
        }
    }
    
    // Update Battery
    const batteryEl = deviceRow.querySelector('.battery-value');
    if (batteryEl && data.battery) {
        const percent = data.battery.percent || 0;
        batteryEl.textContent = `${percent}%`;
        batteryEl.style.color = percent > 50 ? '#4CAF50' : (percent > 20 ? '#FFC107' : '#F44336');
    }
    
    // Update SOS
    const sosEl = deviceRow.querySelector('.sos-value');
    if (sosEl && data.sos_status) {
        sosEl.textContent = data.sos_status;
        sosEl.style.color = data.sos_status === 'Idle' ? '#4CAF50' : '#F44336';
    }
    
    // Update status dot
    const statusDot = deviceRow.querySelector('.status-dot');
    if (statusDot) {
        statusDot.className = 'status-dot online';
    }
}

function updateDeviceMarker(deviceId, data) {
    if (!window.map) return;
    
    let gps = data.gps;
    if (!gps || !gps.latitude || !gps.longitude) return;
    
    const lat = parseFloat(gps.latitude);
    const lng = parseFloat(gps.longitude);
    if (isNaN(lat) || isNaN(lng)) return;
    
    const position = { lat, lng };
    
    // Get or create marker
    if (!window.deviceMarkers) {
        window.deviceMarkers = {};
    }
    
    if (window.deviceMarkers[deviceId]) {
        // Update existing marker
        window.deviceMarkers[deviceId].setPosition(position);
    } else {
        // Create new marker
        const marker = new google.maps.Marker({
            position: position,
            map: window.map,
            title: deviceId,
            icon: {
                path: google.maps.SymbolPath.CIRCLE,
                scale: 10,
                fillColor: data.type === 'lifevest' ? '#FF5722' : '#2196F3',
                fillOpacity: 1,
                strokeColor: '#ffffff',
                strokeWeight: 2
            }
        });
        
        // Add info window
        const infoWindow = new google.maps.InfoWindow({
            content: getMarkerInfoContent(deviceId, data)
        });
        
        marker.addListener('click', () => {
            // Close other info windows
            Object.values(window.deviceMarkers).forEach(m => {
                if (m.infoWindow) m.infoWindow.close();
            });
            infoWindow.open(window.map, marker);
        });
        
        marker.infoWindow = infoWindow;
        window.deviceMarkers[deviceId] = marker;
    }
    
    // Update info window content
    if (window.deviceMarkers[deviceId].infoWindow) {
        window.deviceMarkers[deviceId].infoWindow.setContent(
            getMarkerInfoContent(deviceId, data)
        );
    }
}

function getMarkerInfoContent(deviceId, data) {
    const battery = data.battery ? `${data.battery.percent || 0}%` : 'N/A';
    const sos = data.sos_status || 'Idle';
    const gps = data.gps || {};
    
    return `
        <div style="padding: 12px; min-width: 200px;">
            <h3 style="margin: 0 0 8px 0; font-size: 16px; color: #2196F3;">${deviceId}</h3>
            <div style="font-size: 13px; line-height: 1.6;">
                <div><strong>Location:</strong> ${gps.latitude || 'N/A'}, ${gps.longitude || 'N/A'}</div>
                <div><strong>Battery:</strong> <span style="color: ${battery !== 'N/A' && parseInt(battery) > 50 ? '#4CAF50' : '#F44336'}">${battery}</span></div>
                <div><strong>SOS:</strong> <span style="color: ${sos === 'Idle' ? '#4CAF50' : '#F44336'}">${sos}</span></div>
                <div style="margin-top: 4px; color: #666;"><strong>Last Update:</strong> ${new Date().toLocaleTimeString()}</div>
            </div>
        </div>
    `;
}

function focusDeviceOnMap(deviceId) {
    if (!window.map || !window.deviceMarkers || !window.deviceMarkers[deviceId]) return;
    
    const marker = window.deviceMarkers[deviceId];
    window.map.setCenter(marker.getPosition());
    window.map.setZoom(15);
    
    // Open info window
    if (marker.infoWindow) {
        // Close other info windows
        Object.values(window.deviceMarkers).forEach(m => {
            if (m.infoWindow) m.infoWindow.close();
        });
        marker.infoWindow.open(window.map, marker);
    }
}

// Initialize WebSocket (if websocket_client.js is loaded)
document.addEventListener('DOMContentLoaded', () => {
    if (typeof DeviceWebSocketClient !== 'undefined') {
        window.wsClient = new DeviceWebSocketClient('ws://192.168.137.1:8766');
        
        wsClient.on('onTelemetry', (data) => {
            updateDeviceDisplay(data.device_id, data.data);
            updateDeviceMarker(data.device_id, data.data);
        });
        
        wsClient.on('onSOS', (data) => {
            showSOSNotification(data);
        });
        
        wsClient.on('onDeviceStatus', (data) => {
            updateDeviceStatusIndicator(data.device_id, data.status);
        });
        
        wsClient.connect();
    }
});

function showSOSNotification(data) {
    const notification = document.createElement('div');
    notification.className = 'notification notification-error show';
    notification.innerHTML = `🚨 SOS ALERT from ${data.device_id}!`;
    document.body.appendChild(notification);
    
    setTimeout(() => {
        notification.classList.remove('show');
        setTimeout(() => notification.remove(), 300);
    }, 5000);
    
    // Focus on device
    focusDeviceOnMap(data.device_id);
}

function updateDeviceStatusIndicator(deviceId, status) {
    const deviceRow = document.querySelector(`[data-device-id="${deviceId}"]`);
    if (!deviceRow) return;
    
    const statusDot = deviceRow.querySelector('.status-dot');
    if (statusDot) {
        statusDot.className = `status-dot ${status}`;
    }
}

// ============ WebSocket Auto-Connection ============
(function initWebSocket() {
    const statusEl = document.getElementById('ws-connection-status');
    
    function updateStatus(status) {
        if (!statusEl) return;
        
        statusEl.className = 'ws-status';
        
        switch(status) {
            case 'connected':
                statusEl.classList.add('ws-connected');
                statusEl.innerHTML = '<span class="ws-dot"></span>Connected';
                console.log('[WebSocket] ✓ Connected');
                break;
            case 'disconnected':
                statusEl.classList.add('ws-disconnected');
                statusEl.innerHTML = '<span class="ws-dot"></span>Disconnected';
                console.log('[WebSocket] ✗ Disconnected');
                break;
            case 'connecting':
                statusEl.classList.add('ws-connecting');
                statusEl.innerHTML = '<span class="ws-dot"></span>Connecting...';
                console.log('[WebSocket] ⟳ Connecting...');
                break;
        }
    }
    
    // Check if websocket_client.js loaded
    if (typeof DeviceWebSocketClient === 'undefined') {
        console.warn('[WebSocket] Client library not loaded');
        updateStatus('disconnected');
        return;
    }
    
    // Auto-connect after map loads
    function connectWebSocket() {
        try {
            updateStatus('connecting');
            
            // Try localhost first, then fallback to network IP
            const wsUrls = [
                'ws://localhost:8766',
                'ws://127.0.0.1:8766',
                'ws://192.168.137.1:8766'
            ];
            
            let currentUrl = 0;
            
            window.wsClient = new DeviceWebSocketClient(wsUrls[currentUrl]);
            
            // Connection events
            wsClient.on('onConnect', () => {
                updateStatus('connected');
            });
            
            wsClient.on('onDisconnect', () => {
                updateStatus('disconnected');
                // Try next URL on disconnect
                if (currentUrl < wsUrls.length - 1) {
                    currentUrl++;
                    console.log(`[WebSocket] Trying ${wsUrls[currentUrl]}...`);
                    setTimeout(() => {
                        wsClient = new DeviceWebSocketClient(wsUrls[currentUrl]);
                        wsClient.connect();
                    }, 2000);
                }
            });
            
            wsClient.on('onError', (error) => {
                console.error('[WebSocket] Error:', error);
                updateStatus('disconnected');
            });
            
            // Device events
            wsClient.on('onTelemetry', (data) => {
                console.log('[WebSocket] Telemetry received:', data.device_id);
                updateDeviceDisplay(data.device_id, data.data);
                updateDeviceMarker(data.device_id, data.data);
            });
            
            wsClient.on('onSOS', (data) => {
                console.log('[WebSocket] SOS Alert:', data.device_id);
                showSOSNotification(data);
            });
            
            wsClient.on('onDeviceStatus', (data) => {
                console.log('[WebSocket] Device status:', data.device_id, data.status);
                updateDeviceStatusIndicator(data.device_id, data.status);
            });
            
            // Start connection
            wsClient.connect();
            
        } catch (error) {
            console.error('[WebSocket] Init failed:', error);
            updateStatus('disconnected');
        }
    }
    
    // Wait for map to initialize, then connect
    const checkMapInterval = setInterval(() => {
        if (mapInitialized) {
            clearInterval(checkMapInterval);
            console.log('[WebSocket] Map ready, connecting...');
            setTimeout(connectWebSocket, 1000);
        }
    }, 500);
    
    // Timeout after 10 seconds
    setTimeout(() => {
        clearInterval(checkMapInterval);
        if (!mapInitialized) {
            console.warn('[WebSocket] Map timeout, connecting anyway...');
            connectWebSocket();
        }
    }, 10000);
})();