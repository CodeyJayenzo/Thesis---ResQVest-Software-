// ============================================
// MAP INITIALIZATION - Leaflet + Google Maps Support
// ============================================
let map;
let mapInitialized = false;
let receiverGeofence = null;  // ✅ Store receiver auto-geofence
let receiverZoneVisible = true; // ✅ Toggle receiver zone visibility
let mapCenteredOnReceiver = false; 
let responderMarkers = {}; // ✅ Track if map was auto-centered
let _receiverOfflineCount = 0;  // ✅ Grace counter — only remove geofence after consecutive offline polls
const _RECEIVER_OFFLINE_GRACE = 3; // Number of consecutive offline polls before removing circle
let _lastReceiverPosition = null; // ✅ Remember last receiver position for geofence recreation

// ── Offline timeout (seconds) — device is offline after this many seconds of no data ──
const OFFLINE_TIMEOUT_S = 15;  // ⚡ 15s — fast offline detection (was 60s)

// ── Location history toggle state per device ──
let _locationHistoryLayers = {};  // deviceId -> { polyline, markers[] }
let _locationHistoryVisible = {}; // deviceId -> boolean

// Define global callback for Google Maps API (keep for compatibility)
window.initMap = function() {
    console.log('[MAP] Google Maps callback triggered (currently disabled)');
};

// Initialize Leaflet Map
function initLeafletMap() {
    console.log('[MAP] Initializing Leaflet...');
    const mapEl = document.getElementById('map');
    if(!mapEl) {
        console.error('[MAP] Map element not found!');
        return;
    }
    
    try {
        // Enable editable mode for geofences
        map = L.map('map', {
            editable: true  // Enable Leaflet.Editable
        }).setView([14.5995, 120.9842], 11);
        
        L.tileLayer('https://{s}.tile.openstreetmap.org/{z}/{x}/{y}.png', {
            attribution: '© OpenStreetMap contributors',
            maxZoom: 19
        }).addTo(map);
        
        mapInitialized = true;
        console.log('[MAP] ✓ Leaflet initialized successfully with editable mode');
        
        map.on('click', onMapClick);
        map.on('mousemove', onMapMove);
        console.log('[MAP] ✓ Geofence controls enabled');
        
        // Load saved geofences after map initializes
        loadSavedGeofences();
        
        // Add receiver zone visibility toggle button
        addReceiverZoneToggle();
        
        if(typeof loadDevices === 'function') {
            console.log('[MAP] Loading devices...');
            loadDevices();
        }
        
        // ✅ Immediately load last-known-locations so markers appear before first telemetry poll
        _loadLastKnownLocations(new Set());
        
        if(typeof startTelemetryPolling === 'function') {
            console.log('[MAP] Starting telemetry polling...');
            setTimeout(() => {
                startTelemetryPolling();
            }, 1000);
        }
        
    } catch(error) {
        console.error('[MAP] ✗ Error initializing Leaflet:', error);
    }
}

// Auto-initialize map based on USE_LEAFLET flag
if(typeof USE_LEAFLET !== 'undefined' && USE_LEAFLET) {
    console.log('[MAP] Using Leaflet');
    document.addEventListener('DOMContentLoaded', initLeafletMap);
} else {
    console.log('[MAP] Using Google Maps (currently disabled)');
}

// ============================================
// DROPDOWN MENUS
// ============================================
(function dropdownMenus(){
    const triggers = document.querySelectorAll('.nav-trigger[data-menu]');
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

    // Handle logout button in navbar
    document.querySelectorAll('.nav-trigger[data-action="logout"]').forEach(btn => {
        btn.addEventListener('click', (e) => {
            e.preventDefault();
            window.location.href = '/logout';
        });
    });

    document.addEventListener('click', e=>{
        const btn = e.target.closest('.dropdown button');
        if (!btn) return;
        const action = btn.getAttribute('data-action');
        switch(action){
            case 'logout':
                window.location.href = '/logout';
                break;
            case 'add-account':
                window.location.href = '/auth?form=signup';
                break;
            case 'make-circle':
                setCreateMode('circle');
                break;
            case 'make-box':
                setCreateMode('rectangle');
                break;
            case 'select-geofence':
                setCreateMode('select');
                break;
            case 'delete-geofence':
                deleteSelectedShapes();
                break;
        }
        closeAll();
    });
})();

// ============================================
// PROFILE logic is now in dashboard.html inline script
// ============================================

// ============================================
// GEOFENCE - Editable with Size Display
// ============================================
let createMode = null;
let isDrawingCircle = false;
let circleDraft = null;
let circleCenter = null;
let circleLabel = null;  // Tooltip showing radius

let isDrawingRect = false;
let rectDraft = null;
let rectStart = null;
let rectLabel = null;  // Tooltip showing area

let geofenceShapes = [];

// Helper: Format distance in meters
function formatDistance(meters) {
    if (meters < 1000) {
        return `${Math.round(meters)}m`;
    }
    return `${(meters / 1000).toFixed(2)}km`;
}

// Helper: Format area in square meters
function formatArea(sqMeters) {
    if (sqMeters < 10000) {
        return `${Math.round(sqMeters)}m²`;
    }
    return `${(sqMeters / 10000).toFixed(2)}ha`;
}

// Helper: Make geofence editable and show size
function makeGeofenceEditable(shape, type, fenceId) {
    if (!shape) return;
    
    // Create permanent tooltip to show size
    let tooltip = L.tooltip({
        permanent: true,
        direction: 'center',
        className: 'geofence-size-label'
    });
    
    // Create center drag handle marker
    let dragHandle = null;
    
    // Update tooltip content based on type
    function updateTooltip() {
        if (type === 'circle') {
            const radius = shape.getRadius();
            const radiusKm = (radius / 1000).toFixed(2);
            tooltip.setContent(`${radiusKm} km`);
            tooltip.setLatLng(shape.getLatLng());
            
            // Update drag handle position
            if (dragHandle) {
                dragHandle.setLatLng(shape.getLatLng());
            }
        } else if (type === 'rectangle') {
            const bounds = shape.getBounds();
            const ne = bounds.getNorthEast();
            const sw = bounds.getSouthWest();
            
            // Calculate area in km²
            const width = map.distance(L.latLng(sw.lat, sw.lng), L.latLng(sw.lat, ne.lng));
            const height = map.distance(L.latLng(sw.lat, sw.lng), L.latLng(ne.lat, sw.lng));
            const areaM2 = width * height;
            const areaKm2 = (areaM2 / 1000000).toFixed(2);
            
            tooltip.setContent(`${areaKm2} km²`);
            tooltip.setLatLng(bounds.getCenter());
            
            // Update drag handle position
            if (dragHandle) {
                dragHandle.setLatLng(bounds.getCenter());
            }
        }
    }
    
    // Create center drag handle (move icon)
    function createDragHandle() {
        const center = type === 'circle' ? shape.getLatLng() : shape.getBounds().getCenter();
        
        dragHandle = L.marker(center, {
            icon: L.divIcon({
                html: `<div class="geofence-drag-handle">✥</div>`,
                className: 'geofence-drag-handle-wrapper',
                iconSize: [30, 30],
                iconAnchor: [15, 15]
            }),
            draggable: true,
            zIndexOffset: 1000,
            interactive: true
        }).addTo(map);
        
        // Handle dragging
        dragHandle.on('drag', (e) => {
            const newCenter = e.latlng;
            
            if (type === 'circle') {
                // Move circle to new center
                const radius = shape.getRadius();
                shape.setLatLng(newCenter);
            } else if (type === 'rectangle') {
                // Move rectangle to new center
                const oldBounds = shape.getBounds();
                const oldCenter = oldBounds.getCenter();
                
                // Calculate offset
                const latOffset = newCenter.lat - oldCenter.lat;
                const lngOffset = newCenter.lng - oldCenter.lng;
                
                // Apply offset to all corners
                const newBounds = L.latLngBounds(
                    [oldBounds.getSouth() + latOffset, oldBounds.getWest() + lngOffset],
                    [oldBounds.getNorth() + latOffset, oldBounds.getEast() + lngOffset]
                );
                
                shape.setBounds(newBounds);
            }
            
            updateTooltip();
        });
        
        // Save changes when drag ends
        dragHandle.on('dragend', () => {
            saveGeofenceUpdate(shape, type, fenceId);
        });
        
        console.log(`[GEOFENCE] ✓ Added drag handle to ${type}`);
    }
    
    // Function to update drag handle visibility based on mode
    function updateDragHandleState() {
        if (!dragHandle) return;
        
        if (createMode === 'select') {
            // In select mode, hide drag handle and disable vertex editing
            dragHandle.getElement()?.style.setProperty('display', 'none', 'important');
            dragHandle.dragging?.disable();
            
            // Disable vertex editing
            if (typeof shape.disableEdit === 'function') {
                shape.disableEdit();
            }
        } else {
            // In other modes, show drag handle and enable editing
            dragHandle.getElement()?.style.setProperty('display', '', '');
            dragHandle.dragging?.enable();
            
            // Enable vertex editing
            if (typeof shape.enableEdit === 'function') {
                shape.enableEdit();
            }
        }
    }
    
    // Store the update function so we can call it when mode changes
    shape._updateDragHandleState = updateDragHandleState;
    
    // Initial tooltip and drag handle
    updateTooltip();
    shape.bindTooltip(tooltip);
    createDragHandle();
    
    // Set initial drag handle state
    if (shape._updateDragHandleState) {
        shape._updateDragHandleState();
    }
    
    // Make shape editable (vertices can be dragged)
    if (typeof shape.enableEdit === 'function') {
        shape.enableEdit();
    }
    
    // Listen for edit events
    shape.on('editable:editing', updateTooltip);
    shape.on('editable:dragend', () => {
        updateTooltip();
        saveGeofenceUpdate(shape, type, fenceId);
    });
    
    shape.on('editable:vertex:dragend', () => {
        updateTooltip();
        saveGeofenceUpdate(shape, type, fenceId);
    });
    
    // Store drag handle reference on shape for cleanup
    shape._dragHandle = dragHandle;
    
    console.log(`[GEOFENCE] ✓ Made ${type} editable with size display and drag handle`);
}

// Helper: Save geofence updates to database
async function saveGeofenceUpdate(shape, type, fenceId) {
    if (!fenceId) {
        console.warn('[GEOFENCE] No fence ID - cannot save update');
        return;
    }
    
    let updateData = { type };
    
    if (type === 'circle') {
        const center = shape.getLatLng();
        const radius = shape.getRadius();
        updateData.center = { lat: center.lat, lng: center.lng };
        updateData.radius = radius;
    } else if (type === 'rectangle') {
        const bounds = shape.getBounds();
        updateData.bounds = {
            north: bounds.getNorth(),
            south: bounds.getSouth(),
            east: bounds.getEast(),
            west: bounds.getWest()
        };
    }
    
    try {
        const response = await fetch(`/api/geofences/${fenceId}`, {
            method: 'PATCH',
            headers: { 'Content-Type': 'application/json' },
            body: JSON.stringify(updateData)
        });
        
        const result = await response.json();
        if (result.success) {
            console.log(`[GEOFENCE] ✓ Updated ${type} ${fenceId} in database`);
        } else {
            console.error(`[GEOFENCE] ✗ Failed to update ${type}:`, result.error);
        }
    } catch (error) {
        console.error('[GEOFENCE] ✗ Update request failed:', error);
    }
}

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
    
    const container = map.getContainer();
    
    // Remove all mode classes first
    container.classList.remove('select-mode');
    
    if (isDrawingCircle || isDrawingRect || createMode === 'circle' || createMode === 'rectangle') {
        container.style.cursor = 'crosshair';
    } else if (createMode === 'select') {
        container.style.cursor = 'pointer';
        container.classList.add('select-mode');
    } else {
        container.style.cursor = '';
    }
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
    
    // Update drag handle states on all geofences when mode changes
    updateAllDragHandleStates();
}

// Helper function to update all drag handle states
function updateAllDragHandleStates() {
    geofenceShapes.forEach(entry => {
        if (entry.shape && entry.shape._updateDragHandleState) {
            entry.shape._updateDragHandleState();
        }
    });
}

function cancelDrafts(){
    if (circleDraft) {
        map.removeLayer(circleDraft);
        if (circleLabel) map.removeLayer(circleLabel);
    }
    if (rectDraft) {
        map.removeLayer(rectDraft);
        if (rectLabel) map.removeLayer(rectLabel);
    }
    
    circleDraft = null;
    circleCenter = null;
    circleLabel = null;
    isDrawingCircle = false;
    
    rectDraft = null;
    rectStart = null;
    rectLabel = null;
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
    
    shape.on('click', (ev) => {
        if (createMode !== 'select') return;
        L.DomEvent.stopPropagation(ev);
        entry.selected = !entry.selected;
        if (entry.selected){
            shape.setStyle({
                color:'#FFEB3B',
                weight:3,
                fillOpacity: (type==='circle'?0.35:0.30)
            });
        } else {
            shape.setStyle({
                color:entry.baseStroke,
                weight:2,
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
        
        circleDraft = L.circle(circleCenter, {
            radius: 1,
            color:'#FF9800',
            weight:2,
            fillColor:'#FF9800',
            fillOpacity:0.15
        }).addTo(map);
        
        // Add live radius label
        circleLabel = L.tooltip({
            permanent: true,
            direction: 'center',
            className: 'geofence-size-label drawing'
        }).setLatLng(circleCenter).setContent('Radius: 1m').addTo(map);
        
        isDrawingCircle = true;
        return;
    }
    finalizeCircle();
}

async function finalizeCircle(){
    if (!circleDraft) return;
    
    circleDraft.setStyle({
        color:'#4CAF50',
        fillColor:'#4CAF50',
        fillOpacity:0.20,
        weight:2
    });
    
    const center = circleDraft.getLatLng();
    const radius = circleDraft.getRadius();
    
    // Remove temporary label
    if (circleLabel) map.removeLayer(circleLabel);
    
    try {
        const response = await fetch('/api/geofences', {
            method: 'POST',
            headers: { 'Content-Type': 'application/json' },
            body: JSON.stringify({
                type: 'circle',
                center: { lat: center.lat, lng: center.lng },
                radius: radius
            })
        });
        
        const result = await response.json();
        if (result.success) {
            circleDraft.fenceId = result.id;
            console.log('[GEOFENCE] ✓ Circle saved:', result.id);
            
            // Make it editable and show size
            makeGeofenceEditable(circleDraft, 'circle', result.id);
        } else {
            console.error('[GEOFENCE] ✗ Failed to save circle:', result.error);
        }
    } catch (error) {
        console.error('[GEOFENCE] ✗ Failed to save circle:', error);
    }
    
    attachSelection(circleDraft,'circle');
    circleDraft = null;
    circleCenter = null;
    circleLabel = null;
    isDrawingCircle = false;
}

function handleRectClick(latLng){
    if (!isDrawingRect){
        cancelDrafts();
        rectStart = latLng;
        
        rectDraft = L.rectangle([[latLng.lat, latLng.lng], [latLng.lat, latLng.lng]], {
            color:'#FF5722',
            weight:2,
            fillColor:'#FF5722',
            fillOpacity:0.15
        }).addTo(map);
        
        // Add live area label
        rectLabel = L.tooltip({
            permanent: true,
            direction: 'center',
            className: 'geofence-size-label drawing'
        }).setLatLng(latLng).setContent('Area: 0m²').addTo(map);
        
        isDrawingRect = true;
        return;
    }
    finalizeRectangle();
}

async function finalizeRectangle(){
    if (!rectDraft) return;
    
    rectDraft.setStyle({
        color:'#2196F3',
        fillColor:'#2196F3',
        fillOpacity:0.15
    });
    
    const bounds = rectDraft.getBounds();
    
    // Remove temporary label
    if (rectLabel) map.removeLayer(rectLabel);
    
    try {
        const response = await fetch('/api/geofences', {
            method: 'POST',
            headers: { 'Content-Type': 'application/json' },
            body: JSON.stringify({
                type: 'rectangle',
                bounds: {
                    north: bounds.getNorth(),
                    south: bounds.getSouth(),
                    east: bounds.getEast(),
                    west: bounds.getWest()
                }
            })
        });
        
        const result = await response.json();
        if (result.success) {
            rectDraft.fenceId = result.id;
            console.log('[GEOFENCE] ✓ Rectangle saved:', result.id);
            
            // Make it editable and show size
            makeGeofenceEditable(rectDraft, 'rectangle', result.id);
        } else {
            console.error('[GEOFENCE] ✗ Failed to save rectangle:', result.error);
        }
    } catch (error) {
        console.error('[GEOFENCE] ✗ Failed to save rectangle:', error);
    }
    
    attachSelection(rectDraft,'rectangle');
    rectDraft = null;
    rectStart = null;
    rectLabel = null;
    isDrawingRect = false;
}

function onMapClick(e){
    const latLng = e.latlng;
    
    if (createMode === 'circle') handleCircleClick(latLng);
    else if (createMode === 'rectangle') handleRectClick(latLng);
}

function onMapMove(e){
    const latLng = e.latlng;
    
    // Update circle during drawing
    if (isDrawingCircle && circleDraft && circleCenter){
        const dist = circleCenter.distanceTo(latLng);
        circleDraft.setRadius(Math.max(dist, 1));
        
        // Update live label
        if (circleLabel) {
            circleLabel.setContent(`Radius: ${formatDistance(dist)}`);
        }
    }
    
    // Update rectangle during drawing
    if (isDrawingRect && rectDraft && rectStart){
        const bounds = L.latLngBounds(rectStart, latLng);
        rectDraft.setBounds(bounds);
        
        // Calculate and show area
        if (rectLabel) {
            const ne = bounds.getNorthEast();
            const sw = bounds.getSouthWest();
            const width = map.distance(L.latLng(sw.lat, sw.lng), L.latLng(sw.lat, ne.lng));
            const height = map.distance(L.latLng(sw.lat, sw.lng), L.latLng(ne.lat, sw.lng));
            const area = width * height;
            
            rectLabel.setLatLng(bounds.getCenter());
            rectLabel.setContent(`Area: ${formatArea(area)}`);
        }
    }
}

async function deleteSelectedShapes(){
    const idsToDelete = [];
    
    geofenceShapes = geofenceShapes.filter(entry=>{
        if (entry.selected){
            if (entry.shape.fenceId) {
                idsToDelete.push(entry.shape.fenceId);
            }
            
            // Remove drag handle if exists
            if (entry.shape._dragHandle) {
                map.removeLayer(entry.shape._dragHandle);
            }
            
            map.removeLayer(entry.shape);
            return false;
        }
        return true;
    });
    
    if (idsToDelete.length > 0) {
        try {
            const response = await fetch('/api/geofences', {
                method: 'DELETE',
                headers: { 'Content-Type': 'application/json' },
                body: JSON.stringify({ ids: idsToDelete })
            });
            
            const result = await response.json();
            if (result.success) {
                console.log(`[GEOFENCE] ✓ Deleted ${idsToDelete.length} geofences`);
            }
        } catch (error) {
            console.error('[GEOFENCE] ✗ Failed to delete:', error);
        }
    }
}

// Load saved geofences and make them editable
async function loadSavedGeofences() {
    
    try {
        console.log('[GEOFENCE] Loading saved geofences...');
        const response = await fetch('/api/geofences');
        const result = await response.json();
        
        if (result.success && result.geofences && result.geofences.length > 0) {
            console.log(`[GEOFENCE] Found ${result.geofences.length} saved geofences`);
            
            result.geofences.forEach(fence => {
                // Skip auto-generated geofences (receiver zone) — managed by createReceiverGeofence()
                if (fence.auto_generated) return;
                
                let shape;
                
                // CIRCLE GEOFENCE
                if (fence.type === 'circle' && fence.center && fence.radius) {
                    if (!fence.center.lat || !fence.center.lng) {
                        console.warn('[GEOFENCE] ⚠ Invalid circle center:', fence);
                        return;
                    }
                    
                    shape = L.circle(
                        [fence.center.lat, fence.center.lng],
                        {
                            radius: fence.radius,
                            color: '#4CAF50',
                            fillColor: '#4CAF50',
                            fillOpacity: 0.20,
                            weight: 2
                        }
                    ).addTo(map);
                    
                    console.log(`[GEOFENCE] ✓ Loaded circle at [${fence.center.lat}, ${fence.center.lng}] radius ${fence.radius}m`);
                }
                // RECTANGLE GEOFENCE
                else if (fence.type === 'rectangle' && fence.bounds) {
                    if (typeof fence.bounds.north === 'undefined' || 
                        typeof fence.bounds.south === 'undefined' || 
                        typeof fence.bounds.east === 'undefined' || 
                        typeof fence.bounds.west === 'undefined') {
                        console.warn('[GEOFENCE] ⚠ Invalid rectangle bounds:', fence);
                        return;
                    }
                    
                    const north = parseFloat(fence.bounds.north);
                    const south = parseFloat(fence.bounds.south);
                    const east = parseFloat(fence.bounds.east);
                    const west = parseFloat(fence.bounds.west);
                    
                    if (isNaN(north) || isNaN(south) || isNaN(east) || isNaN(west)) {
                        console.warn('[GEOFENCE] ⚠ Invalid rectangle coordinate values:', fence.bounds);
                        return;
                    }
                    
                    const bounds = [
                        [south, west],
                        [north, east]
                    ];
                    
                    shape = L.rectangle(bounds, {
                        color: '#2196F3',
                        fillColor: '#2196F3',
                        fillOpacity: 0.15,
                        weight: 2
                    }).addTo(map);
                    
                    console.log(`[GEOFENCE] ✓ Loaded rectangle bounds: N${north} S${south} E${east} W${west}`);
                }
                
                if (shape) {
                    attachSelection(shape, fence.type);
                    shape.fenceId = fence._id;
                    
                    // Make loaded geofence editable with size display
                    makeGeofenceEditable(shape, fence.type, fence._id);
                }
            });
            
            console.log(`[GEOFENCE] ✓ Successfully loaded ${result.geofences.length} geofences`);
            
            // Update all drag handle states to match current mode
            updateAllDragHandleStates();
        } else {
            console.log('[GEOFENCE] No saved geofences found');
        }
    } catch (error) {
        console.error('[GEOFENCE] ✗ Failed to load geofences:', error);
    }
}

document.addEventListener('keydown',(e)=>{
    if (e.key === 'Escape'){
        cancelDrafts();
        createMode = null;
        updateCreationUI();
        applyCursor();
    }
});

// ============================================
// DEVICE MANAGEMENT — New Table-Row Layout
// ============================================

// ── SOS Area: track which devices are currently in the SOS list ──
let _sosAreaDevices = new Set();
let _sosHotlinesCache = {}; // deviceId -> sorted hotline array
let _sosAlertIdMap = {};    // deviceId -> alert._id  (populated by checkForSOSAlerts)

// Render an SOS device card for the SOS Area section
function _renderSOSCard(deviceId) {
    const card = document.createElement('div');
    card.className = 'sos-area-card';
    card.setAttribute('data-sos-device-id', deviceId);

    const data = window.latestTelemetry[deviceId] || {};
    const deviceName = data.device_name || '';
    const gps = data.gps || {};
    const lat = gps.latitude ? parseFloat(gps.latitude).toFixed(5) : '—';
    const lng = gps.longitude ? parseFloat(gps.longitude).toFixed(5) : '—';
    const battery = data.battery ? `${data.battery.percent || 0}%` : '—';
    const sosStatus = data.sos_status || 'Active';
    const geofenceBreach = data.geofence_breach || false;
    const isGeofence = sosStatus === 'Geofence' || geofenceBreach;

    card.innerHTML = `
        <div class="sos-card-header">
            <div class="sos-card-info">
                <span class="sos-card-blink">●</span>
                <span class="sos-card-id">${deviceId}</span>
                ${deviceName ? `<span class="sos-card-name">${deviceName}</span>` : ''}
                <span class="sos-card-badge ${isGeofence ? 'geofence' : 'emergency'}">${isGeofence ? 'GEOFENCE' : 'SOS'}</span>
            </div>
            <button class="sos-card-locate" title="Locate on map" data-device-id="${deviceId}">📍</button>
        </div>
        <div class="sos-card-details">
            <span class="sos-detail"><span class="sos-detail-label">GPS</span> ${lat}, ${lng}</span>
            <span class="sos-detail"><span class="sos-detail-label">Battery</span> ${battery}</span>
        </div>
        <div class="sos-card-actions">
            <button class="sos-card-false-alarm" data-device-id="${deviceId}" title="Mark as false alarm">⚠️ False Alarm</button>
        </div>
        <div class="sos-card-hotline-section">
            <button class="sos-hotline-toggle" data-device-id="${deviceId}">
                📞 Nearest Hotlines <span class="sos-hotline-arrow">▾</span>
            </button>
            <div class="sos-hotline-dropdown" id="sosHotlines_${deviceId}" style="display:none;">
                <div class="sos-hotline-loading">Loading hotlines...</div>
            </div>
        </div>
    `;

    // Locate on map
    card.querySelector('.sos-card-locate').addEventListener('click', (e) => {
        e.stopPropagation();
        focusDeviceOnMap(deviceId);
    });

    // Click card to focus
    card.querySelector('.sos-card-header').addEventListener('click', () => {
        focusDeviceOnMap(deviceId);
    });

    // False Alarm button
    card.querySelector('.sos-card-false-alarm').addEventListener('click', async (e) => {
        e.stopPropagation();
        const alertId = _sosAlertIdMap[deviceId];
        if (alertId && !alertId.startsWith('synthetic_')) {
            markFalseAlarm(alertId, deviceId);
        } else {
            // No real alert ID yet — fetch active alerts to find it
            try {
                const resp = await fetch('/api/sos?status=active');
                const result = await resp.json();
                if (result.success && result.alerts) {
                    const match = result.alerts.find(a => a.device_id === deviceId && !a.resolved);
                    if (match) {
                        _sosAlertIdMap[deviceId] = match._id;
                        markFalseAlarm(match._id, deviceId);
                    } else {
                        showToast('⚠️ No active alert found for this device', 'warning');
                    }
                }
            } catch (err) {
                showToast('❌ Failed to look up alert: ' + err.message, 'error');
            }
        }
    });

    // Hotline toggle
    card.querySelector('.sos-hotline-toggle').addEventListener('click', (e) => {
        e.stopPropagation();
        const dropdown = card.querySelector('.sos-hotline-dropdown');
        const arrow = card.querySelector('.sos-hotline-arrow');
        const isOpen = dropdown.style.display !== 'none';
        dropdown.style.display = isOpen ? 'none' : 'block';
        arrow.textContent = isOpen ? '▾' : '▴';
        if (!isOpen) _loadSOSHotlines(deviceId, dropdown);
    });

    return card;
}

// Load closest hotlines for an SOS device
async function _loadSOSHotlines(deviceId, container) {
    const data = window.latestTelemetry[deviceId] || {};
    const gps = data.gps || {};
    const lat = parseFloat(gps.latitude);
    const lng = parseFloat(gps.longitude);

    if (isNaN(lat) || isNaN(lng)) {
        container.innerHTML = '<div class="sos-hotline-empty">No GPS data — cannot find nearest hotlines</div>';
        return;
    }

    // Use cache if available and coordinates haven't changed much
    const cacheKey = `${deviceId}_${lat.toFixed(3)}_${lng.toFixed(3)}`;
    if (_sosHotlinesCache[cacheKey]) {
        _renderSOSHotlineList(container, _sosHotlinesCache[cacheKey], deviceId);
        return;
    }

    container.innerHTML = '<div class="sos-hotline-loading">Loading hotlines...</div>';

    try {
        const response = await fetch('/api/hotlines');
        const result = await response.json();
        if (!result.success || !result.hotlines || result.hotlines.length === 0) {
            container.innerHTML = '<div class="sos-hotline-empty">No hotlines configured</div>';
            return;
        }

        const hotlines = result.hotlines.map(h => {
            const hLat = parseFloat(h.lat);
            const hLng = parseFloat(h.lng);
            let distance = Infinity;
            if (!isNaN(hLat) && !isNaN(hLng)) {
                distance = calculateDistance(lat, lng, hLat, hLng);
            }
            return { ...h, phone: h.hotline || h.phone || 'N/A', distance };
        }).sort((a, b) => a.distance - b.distance);

        _sosHotlinesCache[cacheKey] = hotlines;
        _renderSOSHotlineList(container, hotlines, deviceId);
    } catch (err) {
        container.innerHTML = '<div class="sos-hotline-empty">Failed to load hotlines</div>';
    }
}

function _renderSOSHotlineList(container, hotlines, deviceId) {
    if (!hotlines.length) {
        container.innerHTML = '<div class="sos-hotline-empty">No hotlines found</div>';
        return;
    }

    const maxShow = 5;
    const items = hotlines.slice(0, maxShow).map((h, i) => {
        const distStr = h.distance < 1 ? `${Math.round(h.distance * 1000)}m` : `${h.distance.toFixed(1)}km`;
        const icon = i === 0 ? '🏆' : '📞';
        return `
            <div class="sos-hotline-item ${i === 0 ? 'nearest' : ''}">
                <div class="sos-hotline-info">
                    <span class="sos-hotline-icon">${icon}</span>
                    <span class="sos-hotline-name">${h.name || 'Unknown'}</span>
                    <span class="sos-hotline-dist">${distStr}</span>
                </div>
                <div class="sos-hotline-actions">
                    <a href="tel:${h.phone}" class="sos-hotline-call" title="Call ${h.phone}">📱 ${h.phone}</a>
                </div>
            </div>`;
    }).join('');

    const moreCount = hotlines.length - maxShow;
    const moreHTML = moreCount > 0 ? `<div class="sos-hotline-more">+ ${moreCount} more hotline${moreCount > 1 ? 's' : ''}</div>` : '';

    container.innerHTML = items + moreHTML;
}

// ============================================
// GLOBAL SOS-TO-HOTLINE  (batch alert all SOS devices)
// ============================================
let _globalHotlineInitialized = false;

function _initGlobalHotlineToggle() {
    if (_globalHotlineInitialized) return;
    _globalHotlineInitialized = true;
    const header = document.querySelector('.sos-global-hotline-header');
    const toggle = document.getElementById('sosGlobalHotlineToggle');
    if (!header) return;
    header.addEventListener('click', () => {
        const list = document.getElementById('sosGlobalHotlineList');
        if (!list) return;
        const isOpen = list.style.display !== 'none';
        list.style.display = isOpen ? 'none' : 'block';
        if (toggle) toggle.textContent = isOpen ? '▾' : '▴';
        if (!isOpen) _loadGlobalHotlines();
    });
}

async function _loadGlobalHotlines() {
    const container = document.getElementById('sosGlobalHotlineList');
    if (!container) return;

    // Get centroid of all SOS devices
    let totalLat = 0, totalLng = 0, count = 0;
    for (const deviceId of _sosAreaDevices) {
        const data = window.latestTelemetry[deviceId] || {};
        const gps = data.gps || {};
        const lat = parseFloat(gps.latitude);
        const lng = parseFloat(gps.longitude);
        if (!isNaN(lat) && !isNaN(lng)) {
            totalLat += lat; totalLng += lng; count++;
        }
    }

    if (count === 0) {
        container.innerHTML = '<div class="sos-hotline-empty">No GPS data from SOS devices</div>';
        return;
    }

    const centerLat = totalLat / count;
    const centerLng = totalLng / count;

    container.innerHTML = '<div class="sos-hotline-loading">Loading hotlines...</div>';

    try {
        const response = await fetch('/api/hotlines');
        const result = await response.json();
        if (!result.success || !result.hotlines || result.hotlines.length === 0) {
            container.innerHTML = '<div class="sos-hotline-empty">No hotlines configured</div>';
            return;
        }

        const hotlines = result.hotlines.map(h => {
            const hLat = parseFloat(h.lat);
            const hLng = parseFloat(h.lng);
            let distance = Infinity;
            if (!isNaN(hLat) && !isNaN(hLng)) {
                distance = calculateDistance(centerLat, centerLng, hLat, hLng);
            }
            return { ...h, phone: h.hotline || h.phone || 'N/A', distance };
        }).sort((a, b) => a.distance - b.distance);

        _renderGlobalHotlineList(container, hotlines);
    } catch (err) {
        container.innerHTML = '<div class="sos-hotline-empty">Failed to load hotlines</div>';
    }
}

function _renderGlobalHotlineList(container, hotlines) {
    if (!hotlines.length) {
        container.innerHTML = '<div class="sos-hotline-empty">No hotlines found</div>';
        return;
    }

    const sosDeviceCount = _sosAreaDevices.size;
    const maxShow = 5;
    const items = hotlines.slice(0, maxShow).map((h, i) => {
        const distStr = h.distance < 1 ? `${Math.round(h.distance * 1000)}m` : `${h.distance.toFixed(1)}km`;
        const icon = i === 0 ? '🏆' : '📞';
        const phoneSafe = (h.phone || '').replace(/'/g, "\\'");
        const nameSafe = (h.name || 'Unknown').replace(/'/g, "\\'");
        return `
            <div class="sos-hotline-item ${i === 0 ? 'nearest' : ''}">
                <div class="sos-hotline-info">
                    <span class="sos-hotline-icon">${icon}</span>
                    <span class="sos-hotline-name">${h.name || 'Unknown'}</span>
                    <span class="sos-hotline-dist">${distStr}</span>
                </div>
                <div class="sos-hotline-actions">
                    <a href="tel:${h.phone}" class="sos-hotline-call" title="Call ${h.phone}">📱 ${h.phone}</a>
                    <button class="sos-global-send-btn" onclick="_sendBatchSOSToHotline('${nameSafe}', '${phoneSafe}')" title="Send SOS for all ${sosDeviceCount} devices">
                        📨 Send SOS (${sosDeviceCount})
                    </button>
                </div>
            </div>`;
    }).join('');

    const moreCount = hotlines.length - maxShow;
    const moreHTML = moreCount > 0 ? `<div class="sos-hotline-more">+ ${moreCount} more hotline${moreCount > 1 ? 's' : ''}</div>` : '';

    container.innerHTML = `<div class="sos-global-info">⚡ Sends emergency alert for <strong>${sosDeviceCount}</strong> SOS device${sosDeviceCount > 1 ? 's' : ''} to the selected hotline</div>` + items + moreHTML;
}

async function _sendBatchSOSToHotline(hotlineName, hotlinePhone) {
    if (_sosAreaDevices.size === 0) {
        showToast('⚠️ No SOS devices to alert', 'warning');
        return;
    }

    // Gather all SOS device IDs and their alert IDs
    const deviceIds = Array.from(_sosAreaDevices);
    const alertIds = deviceIds.map(id => _sosAlertIdMap[id] || null).filter(Boolean);

    // Confirm
    const count = deviceIds.length;
    if (!confirm(`Send SOS alert for ${count} device${count > 1 ? 's' : ''} to ${hotlineName} (${hotlinePhone})?`)) {
        return;
    }

    // Disable all send buttons while processing
    document.querySelectorAll('.sos-global-send-btn').forEach(btn => btn.disabled = true);

    try {
        const response = await fetch('/api/sos/batch-alert-hotline', {
            method: 'POST',
            headers: { 'Content-Type': 'application/json' },
            body: JSON.stringify({
                hotline_name: hotlineName,
                hotline_phone: hotlinePhone,
                device_ids: deviceIds,
                alert_ids: alertIds
            })
        });

        const result = await response.json();

        if (result.success) {
            showToast(`✅ SOS sent to ${hotlineName} for ${count} device${count > 1 ? 's' : ''} — Code: ${result.access_code || ''}`, 'success');
        } else {
            showToast(`❌ Failed: ${result.error || 'Unknown error'}`, 'error');
        }
    } catch (err) {
        showToast(`❌ Network error: ${err.message}`, 'error');
    } finally {
        document.querySelectorAll('.sos-global-send-btn').forEach(btn => btn.disabled = false);
    }
}

// Move a device into the SOS Area
function _moveDeviceToSOS(deviceId) {
    if (_sosAreaDevices.has(deviceId)) return; // already there
    _sosAreaDevices.add(deviceId);

    // Hide from normal device list
    const normalRow = document.querySelector(`#deviceList [data-device-id="${deviceId}"]`);
    if (normalRow) normalRow.style.display = 'none';

    // Show SOS section
    const section = document.getElementById('sosAreaSection');
    if (section) section.style.display = '';

    // Initialize global hotline toggle
    _initGlobalHotlineToggle();

    // Render SOS card
    const list = document.getElementById('sosAreaList');
    if (list && !list.querySelector(`[data-sos-device-id="${deviceId}"]`)) {
        list.appendChild(_renderSOSCard(deviceId));
    }

    _updateSOSAreaCount();
}

// Move a device back to the normal list
function _moveDeviceFromSOS(deviceId) {
    if (!_sosAreaDevices.has(deviceId)) return;
    _sosAreaDevices.delete(deviceId);

    // Remove SOS card
    const card = document.querySelector(`[data-sos-device-id="${deviceId}"]`);
    if (card) card.remove();

    // Show in normal device list again
    const normalRow = document.querySelector(`#deviceList [data-device-id="${deviceId}"]`);
    if (normalRow) normalRow.style.display = '';

    // Clear hotline cache
    Object.keys(_sosHotlinesCache).forEach(k => {
        if (k.startsWith(deviceId + '_')) delete _sosHotlinesCache[k];
    });

    _updateSOSAreaCount();

    // Hide SOS section if no more SOS devices
    if (_sosAreaDevices.size === 0) {
        const section = document.getElementById('sosAreaSection');
        if (section) section.style.display = 'none';
    }
}

// Update the SOS device card data (when new telemetry arrives)
function _updateSOSCard(deviceId, data, online) {
    const card = document.querySelector(`[data-sos-device-id="${deviceId}"]`);
    if (!card) return;

    const gps = data.gps || {};
    const lat = gps.latitude ? parseFloat(gps.latitude).toFixed(5) : '—';
    const lng = gps.longitude ? parseFloat(gps.longitude).toFixed(5) : '—';
    const battery = data.battery ? `${data.battery.percent || 0}%` : '—';
    const sosStatus = data.sos_status || 'Active';
    const geofenceBreach = data.geofence_breach || false;
    const isGeofence = sosStatus === 'Geofence' || geofenceBreach;

    const badge = card.querySelector('.sos-card-badge');
    if (badge) {
        badge.className = `sos-card-badge ${isGeofence ? 'geofence' : 'emergency'}`;
        badge.textContent = isGeofence ? 'GEOFENCE' : 'SOS';
    }

    const details = card.querySelector('.sos-card-details');
    if (details) {
        details.innerHTML = `
            <span class="sos-detail"><span class="sos-detail-label">GPS</span> ${lat}, ${lng}</span>
            <span class="sos-detail"><span class="sos-detail-label">Battery</span> ${battery}</span>
        `;
    }
}

function _updateSOSAreaCount() {
    const el = document.getElementById('sosAreaCount');
    if (el) el.textContent = _sosAreaDevices.size;
}

// Helper: render a single device as a grid table row
function _renderDeviceRow(d, isAdmin) {
    const deviceName = d.device_name || d.name || '';
    const row = document.createElement('div');
    row.className = 'device-table-row';
    row.setAttribute('data-device-id', d.device_id);
    row.setAttribute('data-device-name', deviceName);
    row.setAttribute('data-device-type', d.type || 'unknown');

    // Build detail section (expandable) — extra diagnostics + actions
    let detailCells = '';
    if (d.type === 'receiver') {
        detailCells = `
            <div class="detail-cell"><span class="detail-label">Satellite</span><span class="detail-value sat-value">0</span></div>
        `;
    } else {
        detailCells = `
            <div class="detail-cell"><span class="detail-label">Satellite</span><span class="detail-value sat-value">0</span></div>
            <div class="detail-cell"><span class="detail-label">SOS</span><span class="detail-value sos-value">None</span></div>
        `;
    }

    // Device name editing (admin only)
    const nameEditHTML = isAdmin ? `
        <div class="device-name-edit">
            <input type="text" value="${deviceName}" placeholder="Device name..." data-device-id="${d.device_id}">
            <button class="save-name-btn" data-device-id="${d.device_id}">Save</button>
        </div>` : '';

    // Actions  
    let actionsHTML = `
        <button class="btn-device-action btn-toggle-history" data-device-id="${d.device_id}">📍 Trail</button>
        <a href="/alarm-history?device=${d.device_id}" class="btn-device-action">🔔 Alarms</a>`;
    if (isAdmin) {
        actionsHTML += `<button class="btn-device-action delete-device" data-id="${d.device_id}">🗑️ Delete</button>`;
    }

    row.innerHTML = `
        <div class="device-grid-row device-row-main">
            <span class="cell-id" title="${d.device_id}">${d.device_id || 'Unknown'}</span>
            <span class="cell-name" title="${deviceName}">${deviceName || '—'}</span>
            <span class="cell-type"><span class="type-badge ${d.type}">${d.type || '?'}</span></span>
            <span class="cell-status"><span class="status-dot offline"></span><span class="device-row-status status-offline">Offline</span></span>
            <span class="cell-gps gps-value">—</span>
            <span class="cell-battery battery-value">${d.type === 'receiver' ? 'N/A' : '0%'}</span>
            <span class="cell-lora rssi-value"><span class="signal-label-text" style="color:#666">None</span></span>
            <span class="cell-gsm gsm-value"><span class="signal-label-text" style="color:#666">None</span></span>
            <button class="expand-toggle" title="More details">▾</button>
        </div>
        <div class="device-row-details">
            <div class="device-detail-grid">${detailCells}</div>
            ${nameEditHTML}
            <div class="device-row-actions">${actionsHTML}</div>
        </div>
    `;

    // Click grid row to center map on device
    const gridRow = row.querySelector('.device-grid-row');
    gridRow.addEventListener('click', function(e) {
        if (e.target.closest('.expand-toggle')) return; // don't center when toggling expand
        focusDeviceOnMap(d.device_id);
    });

    // Expand/collapse details toggle
    const expandBtn = row.querySelector('.expand-toggle');
    expandBtn.addEventListener('click', function(e) {
        e.stopPropagation();
        const details = row.querySelector('.device-row-details');
        details.classList.toggle('open');
        expandBtn.classList.toggle('open');
    });

    return row;
}

// Helper: attach common event listeners to rendered device list
function _attachDeviceListeners(list, isAdmin) {
    // View / focus on map — handled by grid row click in _renderDeviceRow

    // Location history toggle
    list.querySelectorAll('.btn-toggle-history').forEach(btn => {
        btn.addEventListener('click', (e) => {
            e.preventDefault();
            e.stopPropagation();
            toggleLocationHistory(btn.getAttribute('data-device-id'), btn);
        });
    });

    // Device name save
    list.querySelectorAll('.save-name-btn').forEach(btn => {
        btn.addEventListener('click', async (e) => {
            e.stopPropagation();
            const deviceId = btn.getAttribute('data-device-id');
            const input = btn.parentElement.querySelector('input');
            const newName = (input ? input.value : '').trim();
            try {
                const resp = await fetch(`/api/devices/${deviceId}`, {
                    method: 'PATCH',
                    headers: { 'Content-Type': 'application/json' },
                    body: JSON.stringify({ device_name: newName })
                });
                const result = await resp.json();
                if (result.success) {
                    // Update name cell in grid row
                    const row = list.querySelector(`[data-device-id="${deviceId}"]`);
                    if (row) {
                        row.setAttribute('data-device-name', newName);
                        const nameEl = row.querySelector('.cell-name');
                        if (nameEl) {
                            nameEl.textContent = newName || '—';
                            nameEl.title = newName || '';
                        }
                    }
                    showToast(`✅ Name updated to "${newName || '(none)'}"`, 'success');
                } else {
                    showToast(result.error || 'Failed to update name', 'error');
                }
            } catch (err) {
                showToast('Network error saving name', 'error');
            }
        });
    });

    // Delete device (admin)
    if (isAdmin) {
        list.querySelectorAll('.delete-device').forEach(btn => {
            btn.addEventListener('click', async (e) => {
                e.stopPropagation();
                const deviceId = btn.getAttribute('data-id');
                if (confirm(`Delete device ${deviceId}?\n\nThis will:\n• Remove from dashboard\n• Remotely deregister the device\n• Device will return to setup mode`)) {
                    try {
                        const response = await fetch(`/api/devices/${deviceId}`, { method: 'DELETE' });
                        const result = await response.json();
                        if (result.success) {
                            if (window.deviceMarkers && window.deviceMarkers[deviceId]) {
                                map.removeLayer(window.deviceMarkers[deviceId]);
                                delete window.deviceMarkers[deviceId];
                            }
                            if (window.latestTelemetry) delete window.latestTelemetry[deviceId];
                            if (nearestResponders) delete nearestResponders[deviceId];
                            if (_displayedUnknownAlerts) _displayedUnknownAlerts.delete(deviceId);
                            loadDevices();
                            showToast(`✅ Device ${deviceId} deleted and deregistered`, 'success');
                        } else {
                            alert(result.error || 'Failed to delete device');
                        }
                    } catch (error) {
                        alert('Network error. Please try again.');
                    }
                }
            });
        });
    }
}

// Render devices into the list with section dividers
function _populateDeviceList(list, devices, isAdmin) {
    list.innerHTML = '';

    // Separate by type
    const receivers = devices.filter(d => d.type === 'receiver');
    const lifevests = devices.filter(d => d.type === 'lifevest');

    if (receivers.length > 0) {
        const divider = document.createElement('div');
        divider.className = 'device-section-divider';
        divider.innerHTML = `<span class="section-icon">📡</span> Receivers <span class="section-count">${receivers.length}</span>`;
        list.appendChild(divider);
        receivers.forEach(d => list.appendChild(_renderDeviceRow(d, isAdmin)));
    }

    if (lifevests.length > 0) {
        const divider = document.createElement('div');
        divider.className = 'device-section-divider';
        divider.innerHTML = `<span class="section-icon">🦺</span> Lifevests <span class="section-count">${lifevests.length}</span>`;
        list.appendChild(divider);
        lifevests.forEach(d => list.appendChild(_renderDeviceRow(d, isAdmin)));
    }

    _attachDeviceListeners(list, isAdmin);

    if (typeof window.updateDeviceCount === 'function') {
        window.updateDeviceCount(devices.length);
    }
}

(function(){
    if(APP_ROLE !== 'admin' && APP_ROLE !== 'owner'){
        window.loadDevices = async function(){
            const list = document.getElementById('deviceList');
            if(!list) return;
            list.innerHTML = '<div style="opacity:.6;padding:8px;">Loading...</div>';
            try{
                const r = await fetch('/api/devices');
                const j = await r.json();
                if(!j.success){ list.textContent=j.error||'Error'; return; }
                if(!j.devices.length){ list.textContent='No devices'; return; }
                _populateDeviceList(list, j.devices, false);
            }catch{ list.textContent='Load failed'; }
        };
        return;
    }
    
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
    
    form?.addEventListener('submit', async (e) => {
        e.preventDefault();
        msgEl.textContent = '';
        msgEl.style.color = '#f07d7d';
        
        const formData = new FormData(form);
        const data = {
            type: formData.get('type'),
            device_id: formData.get('device_id'),
            device_key: formData.get('device_key'),
            device_name: (formData.get('device_name') || '').trim()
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
    
    window.loadDevices = async function(){
        const list = document.getElementById('deviceList');
        if(!list) return;
        list.innerHTML = '<div style="opacity:.6;padding:8px;">Loading...</div>';
        try{
            const r = await fetch('/api/devices');
            const j = await r.json();
            if(!j.success){ list.textContent = j.error || 'Error loading devices'; return; }
            if(!j.devices.length){ list.textContent = 'No devices found'; return; }
            _populateDeviceList(list, j.devices, true);
        }catch{ 
            list.textContent='Failed to load devices'; 
        }
    };
})();

// ============================================
// TELEMETRY POLLING
// ============================================
let telemetryInterval = null;
window.latestTelemetry = window.latestTelemetry || {};
window.deviceMarkers = window.deviceMarkers || {};

// ── WebSocket push client ─────────────────────────────────────────────────
// Connects to the WebSocket server as a "web client" so the server can push
// miniz_telemetry / receiver_status messages the instant they arrive.
// This eliminates the 0–5 s polling lag — data appears in < 1 s after REC
// receives the LoRa packet.
(function initDashboardWebSocket() {
    const WS_URL = `ws://${location.hostname}:8765`;
    let _ws = null;
    let _retryMs = 500;  // ⚡ reconnect fast on first disconnect

    function _connect() {
        try {
            _ws = new WebSocket(WS_URL);
        } catch (e) {
            console.warn('[DashWS] Cannot open WebSocket:', e);
            return;
        }

        _ws.onopen = () => {
            _retryMs = 500;
            console.log('[DashWS] Connected to WS server — registering as web client');
            _ws.send(JSON.stringify({ type: 'register_web' }));
        };

        _ws.onmessage = (evt) => {
            try {
                const msg = JSON.parse(evt.data);
                const t = msg.type;
                // Any telemetry / status push → fetch fresh enriched data immediately
                if (t === 'miniz_telemetry' || t === 'receiver_status' ||
                    t === 'sos_created'    || t === 'sos_deactivated') {
                    updateTelemetryData();
                }
            } catch (_) {}
        };

        _ws.onclose = () => {
            console.log(`[DashWS] Disconnected — retrying in ${_retryMs / 1000}s`);
            setTimeout(_connect, _retryMs);
            _retryMs = Math.min(_retryMs * 2, 10000); // exponential back-off, max 10s
        };

        _ws.onerror = () => {}; // silence console noise; onclose will retry
    }

    // Start after DOM is ready so Flask session/cookies are already active
    if (document.readyState === 'loading') {
        document.addEventListener('DOMContentLoaded', _connect);
    } else {
        _connect();
    }
})();

window.startTelemetryPolling = function() {
    // 1 s fallback poll — catches anything the WS push might miss
    telemetryInterval = setInterval(updateTelemetryData, 1000);
    updateTelemetryData(); // immediate first fetch
};

// Check if telemetry is online (uses OFFLINE_TIMEOUT_S)
function _isTelemetryOnline(data) {
    if (!data) return false;
    
    // Check explicit is_online flag first
    if (typeof data.is_online !== 'undefined') return Boolean(data.is_online);
    
    // Check timestamp against offline timeout
    if (data.timestamp) {
        try {
            const lastUpdate = new Date(data.timestamp);
            const now = new Date();
            const diffSeconds = (now - lastUpdate) / 1000;
            return diffSeconds < OFFLINE_TIMEOUT_S;
        } catch (e) {
            console.warn('[Online Check] Invalid timestamp:', data.timestamp, e);
            return false;
        }
    }
    
    console.warn('[Online Check] No timestamp found - marking as offline');
    return false;
}

// ════════════════════════════════════════════════════════════════
// SIGNAL CLASSIFICATION — LoRa RSSI + GSM CSQ → text + color + bars
// ════════════════════════════════════════════════════════════════
function classifyLoRaRSSI(rssi) {
    // rssi is dBm (negative number). Closer to 0 = stronger.
    if (rssi === null || rssi === undefined || rssi === 0) return { label: 'None', color: '#F44336', bars: 0 };
    const r = Number(rssi);
    if (isNaN(r))           return { label: 'None', color: '#F44336', bars: 0 };
    if (r >= -70)           return { label: 'Strong',  color: '#4CAF50', bars: 4 };
    if (r >= -100)          return { label: 'Fair',    color: '#FFC107', bars: 3 };
    if (r >= -120)          return { label: 'Low',     color: '#FF9800', bars: 2 };
    return                         { label: 'Low',     color: '#F44336', bars: 1 };
}

function classifyGSMSignal(csq) {
    // CSQ: 0-31 scale. 99 = unknown.
    if (csq === null || csq === undefined || csq < 0 || csq === 99) return { label: 'None', color: '#F44336', bars: 0 };
    const c = Number(csq);
    if (isNaN(c) || c < 0 || c === 99)  return { label: 'None', color: '#F44336', bars: 0 };
    if (c >= 20)                         return { label: 'Strong',  color: '#4CAF50', bars: 4 };
    if (c >= 15)                         return { label: 'Fair',    color: '#FFC107', bars: 3 };
    if (c >= 10)                         return { label: 'Low',     color: '#FF9800', bars: 2 };
    return                                      { label: 'Low',     color: '#F44336', bars: 1 };
}

/**
 * Build signal bars HTML with 4 bars + color.
 * @param {number} activeBars 0-4
 * @param {string} color CSS color
 * @returns HTML string
 */
function signalBarsHTML(activeBars, color) {
    let html = '<span class="signal-bars">';
    for (let i = 1; i <= 4; i++) {
        const active = i <= activeBars;
        html += `<span class="signal-bar bar-${i}" style="background:${active ? color : '#333'};opacity:${active ? 1 : 0.3}"></span>`;
    }
    html += '</span>';
    return html;
}

function _removeDeviceMarker(deviceId) {
    try {
        const m = window.deviceMarkers && window.deviceMarkers[deviceId];
        if (!m) return;
        if (map && map.hasLayer && map.hasLayer(m)) map.removeLayer(m);
        else if (m.remove) m.remove();
    } catch (e) {
        console.error('[Markers] Remove error for', deviceId, e);
    } finally {
        if (window.deviceMarkers) delete window.deviceMarkers[deviceId];
    }
}

// FIX: Update device display with type-specific data
function updateDeviceDisplay(deviceId, data, online) {
    const deviceRow = document.querySelector(`[data-device-id="${deviceId}"]`);
    if (!deviceRow) return;

    if (typeof online === 'undefined') online = _isTelemetryOnline(data);

    const deviceType = data.device_type || 'unknown';

    // ── Update status badge and view button (new table-row layout) ──
    const statusBadge = deviceRow.querySelector('.device-row-status');
    if (statusBadge) {
        const sosStatus = data.sos_status || 'Idle';
        const geofenceBreach = data.geofence_breach || false;
        if (!online) {
            statusBadge.className = 'device-row-status status-offline';
            statusBadge.textContent = 'Offline';
        } else if (sosStatus === 'Active' || sosStatus === 'Emergency') {
            statusBadge.className = 'device-row-status status-sos';
            statusBadge.textContent = 'SOS';
        } else if (sosStatus === 'Geofence' || geofenceBreach) {
            statusBadge.className = 'device-row-status status-geofence';
            statusBadge.textContent = 'Geofence';
        } else {
            statusBadge.className = 'device-row-status status-normal';
            statusBadge.textContent = 'Normal';
        }
    }
    const viewBtn = deviceRow.querySelector('.device-row-btn');

    // ── SOS Area: move devices between normal list and SOS area ──
    {
        const sosStatus = data.sos_status || 'Idle';
        const geofenceBreach = data.geofence_breach || false;
        const isInSOS = online && (sosStatus === 'Active' || sosStatus === 'Emergency' || sosStatus === 'Geofence' || geofenceBreach);

        if (isInSOS && deviceType === 'lifevest') {
            _moveDeviceToSOS(deviceId);
            _updateSOSCard(deviceId, data, online);
        } else if (_sosAreaDevices.has(deviceId)) {
            _moveDeviceFromSOS(deviceId);
        }
    }

    if (viewBtn) {
        const sosStatus = data.sos_status || 'Idle';
        if (sosStatus === 'Active' || sosStatus === 'Emergency') {
            viewBtn.textContent = 'View SOS';
            viewBtn.className = 'device-row-btn btn-sos view-device';
        } else {
            viewBtn.textContent = 'View';
            viewBtn.className = 'device-row-btn view-device';
        }
    }

    // Update GSM Signal (both device types have GSM) — text label for grid
    const gsmEl = deviceRow.querySelector('.gsm-value');
    if (gsmEl) {
        const gsm = (data && data.gsm) ? data.gsm : {};
        const csq = gsm.signal_strength || gsm.csq || -1;
        const simReady = gsm.sim_ready || false;
        const simStatus = gsm.sim_status || 'UNKNOWN';
        
        if (!online) {
            gsmEl.innerHTML = `${signalBarsHTML(0, '#F44336')}<span class="signal-label-text" style="color:#666">None</span>`;
            gsmEl.title = 'Offline';
        } else if (simStatus === 'NO_SIM') {
            gsmEl.innerHTML = `${signalBarsHTML(0, '#F44336')}<span class="signal-label-text" style="color:#F44336">No SIM</span>`;
            gsmEl.title = 'No SIM';
        } else if (!simReady) {
            gsmEl.innerHTML = `${signalBarsHTML(0, '#FF9800')}<span class="signal-label-text" style="color:#FF9800">Init...</span>`;
            gsmEl.title = 'Initializing...';
        } else {
            const cls = classifyGSMSignal(csq);
            gsmEl.innerHTML = `${signalBarsHTML(cls.bars, cls.color)}<span class="signal-label-text" style="color:${cls.color}">${cls.label}</span>`;
            gsmEl.title = cls.label;
        }
    }
    
    // ✅ Detect GSM fallback mode
    const commMode = (data && data.comm_mode) ? data.comm_mode : 'LoRa';
    const isGsmFallback = commMode === 'GSM';

    // Update LoRa RSSI (both device types) — text label for grid
    const rssiEl = deviceRow.querySelector('.rssi-value');
    if (rssiEl) {
        if (!online) {
            rssiEl.innerHTML = `${signalBarsHTML(0, '#F44336')}<span class="signal-label-text" style="color:#666">None</span>`;
            rssiEl.title = 'Offline';
        } else if (isGsmFallback) {
            rssiEl.innerHTML = `${signalBarsHTML(0, '#FF9800')}<span class="signal-label-text" style="color:#FF9800">N/A</span>`;
            rssiEl.title = 'GSM Fallback — LoRa unavailable';
        } else {
            const lora = (data && data.lora) ? data.lora : {};
            const rssi = lora.last_rssi || lora.rssi || null;
            const cls = classifyLoRaRSSI(rssi);
            rssiEl.innerHTML = `${signalBarsHTML(cls.bars, cls.color)}<span class="signal-label-text" style="color:${cls.color}">${cls.label}</span>`;
            rssiEl.title = cls.label;
        }
    }

    // ✅ GSM Fallback badge — show/hide on device header
    const headerEl = deviceRow.querySelector('.device-row-main');
    if (headerEl) {
        let badge = headerEl.querySelector('.comm-mode-badge');
        if (isGsmFallback && online) {
            if (!badge) {
                badge = document.createElement('span');
                badge.className = 'comm-mode-badge';
                const expandBtn = headerEl.querySelector('.expand-toggle');
                if (expandBtn) {
                    headerEl.insertBefore(badge, expandBtn);
                } else {
                    headerEl.appendChild(badge);
                }
            }
            badge.textContent = '📱 GSM';
            badge.style.display = '';
        } else if (badge) {
            badge.style.display = 'none';
        }
    }
    
    // ✅ Update Satellite data (both receiver and lifevest)
    const satEl = deviceRow.querySelector('.sat-value');
    if (satEl) {
        if (!online) {
            satEl.textContent = '0';
            satEl.style.color = '#666';
        } else {
            const gps = (data && data.gps) ? data.gps : {};
            const satCount = gps.satellite_count != null ? gps.satellite_count : null;
            const snr = gps.average_snr || gps.signal_strength || 0;
            const hasFix = gps.latitude != null && gps.longitude != null;

            if (satCount === null) {
                satEl.textContent = '0';
                satEl.style.color = '#666';
            } else if (satCount === 0) {
                satEl.textContent = '0 — No signal';
                satEl.style.color = '#F44336';
            } else if (!hasFix) {
                satEl.textContent = `${satCount} — Searching...`;
                satEl.style.color = '#FFC107';
            } else {
                satEl.textContent = `${satCount} ✓ (${snr.toFixed(0)}dB)`;
                satEl.style.color = snr > 25 ? '#4CAF50' : (snr > 15 ? '#FFC107' : '#F44336');
            }
        }
    }

    // Update Battery (ONLY for lifevest)
    const batteryEl = deviceRow.querySelector('.battery-value');
    if (batteryEl) {
        if (!online) {
            batteryEl.textContent = deviceType === 'receiver' ? 'N/A' : '0%';
            batteryEl.style.color = '#666';
        } else if (deviceType === 'lifevest' && data && data.battery) {
            const percent = data.battery.percent || 0;
            const solarState = data.battery.solar_state || 0;
            const solarLabels = { 0: '', 1: ' ⚡', 2: ' ✗⚡', 3: '' };
            const solarSuffix = solarLabels[solarState] || '';
            batteryEl.textContent = `${percent}%${solarSuffix}`;
            batteryEl.style.color = percent > 50 ? '#4CAF50' : (percent > 20 ? '#FFC107' : '#F44336');
        } else {
            batteryEl.textContent = deviceType === 'receiver' ? 'N/A' : '0%';
            batteryEl.style.color = '#666';
        }
    }

    // Update GPS Location display (grid cell)
    // When offline, keep the last known GPS instead of clearing to 'None'
    const gpsEl = deviceRow.querySelector('.gps-value');
    if (gpsEl) {
        const gps = (data && data.gps) ? data.gps : {};
        if (!online) {
            // Keep whatever GPS text is already displayed (last known location)
            // Only update styling to indicate it's stale
            if (gpsEl.textContent && gpsEl.textContent !== '—' && gpsEl.textContent !== 'None' && gpsEl.textContent !== 'No Fix') {
                gpsEl.style.color = '#888';
                gpsEl.title = (gpsEl.title || '') + ' (Last known — offline)';
            } else {
                gpsEl.textContent = 'None';
                gpsEl.style.color = '#666';
            }
        } else if (gps.latitude && gps.longitude) {
            const lat = parseFloat(gps.latitude).toFixed(4);
            const lng = parseFloat(gps.longitude).toFixed(4);
            gpsEl.textContent = `${lat}, ${lng}`;
            gpsEl.style.color = '#8393a7';
            gpsEl.title = `${gps.latitude}, ${gps.longitude}`;
        } else {
            gpsEl.textContent = 'No Fix';
            gpsEl.style.color = '#FF9800';
        }
    }

    // Update SOS (ONLY for lifevest)
    const sosEl = deviceRow.querySelector('.sos-value');
    if (sosEl) {
        if (!online) {
            sosEl.textContent = 'None';
            sosEl.style.color = '#666';
            sosEl.style.fontWeight = 'normal';
        } else if (deviceType === 'lifevest' && data && data.sos_status) {
            const status = data.sos_status;
            const geofenceBreach = data.geofence_breach || false;
            
            // Display status with icon
            if (status === 'Active') {
                sosEl.textContent = '🚨 EMERGENCY';
                sosEl.style.color = '#F44336';
                sosEl.style.fontWeight = 'bold';
            } else if (status === 'Geofence' || geofenceBreach) {
                sosEl.textContent = '⚠️ OUTSIDE ZONE';
                sosEl.style.color = '#FFC107';
                sosEl.style.fontWeight = 'bold';
            } else {
                sosEl.textContent = '✓ Safe';
                sosEl.style.color = '#4CAF50';
                sosEl.style.fontWeight = 'normal';
            }
        } else {
            sosEl.textContent = deviceType === 'receiver' ? 'N/A' : 'None';
            sosEl.style.color = '#666';
            sosEl.style.fontWeight = 'normal';
        }
    }

    // Update status dot (online/offline indicator)
    const statusDot = deviceRow.querySelector('.status-dot');
    if (statusDot) {
        statusDot.className = online ? 'status-dot online' : 'status-dot offline';
    }
}

function updateAllDeviceStatusUI() {
    const noSigHTML = `${signalBarsHTML(0, '#F44336')}<span class="signal-label-text" style="color:#666">None</span>`;
    document.querySelectorAll('[data-device-id]').forEach(row => {
        const deviceType = row.getAttribute('data-device-type') || 'unknown';
        const statusDot = row.querySelector('.status-dot');
        if (statusDot) statusDot.className = 'status-dot offline';
        const statusBadge = row.querySelector('.device-row-status');
        if (statusBadge) { statusBadge.className = 'device-row-status status-offline'; statusBadge.textContent = 'Offline'; }
        const gsmEl = row.querySelector('.gsm-value');
        if (gsmEl) { gsmEl.innerHTML = noSigHTML; gsmEl.title = 'Offline'; }
        const rssiEl = row.querySelector('.rssi-value');
        if (rssiEl) { rssiEl.innerHTML = noSigHTML; rssiEl.title = 'Offline'; }
        const batteryEl = row.querySelector('.battery-value');
        if (batteryEl) { batteryEl.textContent = deviceType === 'receiver' ? 'N/A' : '0%'; batteryEl.style.color = '#666'; }
        const sosEl = row.querySelector('.sos-value');
        if (sosEl) { sosEl.textContent = 'None'; sosEl.style.color = '#666'; }
        const gpsEl = row.querySelector('.gps-value');
        if (gpsEl) {
            // Keep last known GPS coordinates — only dim the color
            if (gpsEl.textContent && gpsEl.textContent !== '—' && gpsEl.textContent !== 'None' && gpsEl.textContent !== 'No Fix') {
                gpsEl.style.color = '#888';
            } else {
                gpsEl.textContent = 'None'; gpsEl.style.color = '#666';
            }
        }
        const satEl = row.querySelector('.sat-value');
        if (satEl) { satEl.textContent = '0'; satEl.style.color = '#666'; }
    });
}

// ============================================
// DEVICE MARKERS - UPDATE LOGIC (FIXED SIZE)
// ============================================
// Smoothly animate a marker from its current position to a new one
function _animateMarkerMove(marker, toLatLng, duration) {
    const from = marker.getLatLng();
    const start = performance.now();
    // Cancel any running animation on this marker
    if (marker._animFrame) cancelAnimationFrame(marker._animFrame);
    function step(now) {
        const t = Math.min((now - start) / duration, 1);
        const ease = t < 0.5 ? 2 * t * t : -1 + (4 - 2 * t) * t; // ease-in-out
        marker.setLatLng([
            from.lat + (toLatLng.lat - from.lat) * ease,
            from.lng + (toLatLng.lng - from.lng) * ease
        ]);
        if (t < 1) marker._animFrame = requestAnimationFrame(step);
    }
    marker._animFrame = requestAnimationFrame(step);
}

function _markerStyle(deviceType, isOnline, sosStatus, geofenceBreach) {
    // Color scheme: Blue=receiver, Green=normal lifevest, Red=SOS, Yellow=geofence breach
    if (deviceType === 'receiver') {
        return {
            radius: 9,
            color: isOnline ? '#1565C0' : '#555555',
            fillColor: isOnline ? '#2196F3' : '#444444',
            fillOpacity: isOnline ? 0.85 : 0.45,
            weight: 2,
            opacity: isOnline ? 1 : 0.6
        };
    }
    // Lifevest — color depends on SOS/geofence status
    if (isOnline && (sosStatus === 'Active' || sosStatus === 'Emergency')) {
        return {
            radius: 11,
            color: '#B71C1C',
            fillColor: '#F44336',
            fillOpacity: 0.95,
            weight: 3,
            opacity: 1
        };
    }
    if (isOnline && (sosStatus === 'Geofence' || geofenceBreach)) {
        return {
            radius: 10,
            color: '#E65100',
            fillColor: '#FF9800',
            fillOpacity: 0.9,
            weight: 2,
            opacity: 1
        };
    }
    return {
        radius: 9,
        color: isOnline ? '#2E7D32' : '#555555',
        fillColor: isOnline ? '#4CAF50' : '#444444',
        fillOpacity: isOnline ? 0.9 : 0.45,
        weight: 2,
        opacity: isOnline ? 1 : 0.6
    };
}

function updateDeviceMarker(deviceId, data) {
    if (!window.map) return;

    let gps = data.gps;
    if (!gps || !gps.latitude || !gps.longitude) return;

    const lat = parseFloat(gps.latitude);
    const lng = parseFloat(gps.longitude);
    if (isNaN(lat) || isNaN(lng)) return;

    const position = L.latLng(lat, lng);
    const deviceType = data.device_type || 'unknown';
    const isOnline = _isTelemetryOnline(data);
    const sosStatus = data.sos_status || 'Idle';
    const geofenceBreach = data.geofence_breach || false;

    if (!window.deviceMarkers) window.deviceMarkers = {};

    // Auto-center map on receiver device (ONCE when first detected)
    if (deviceType === 'receiver') {
        if (!mapCenteredOnReceiver) {
            console.log(`[MAP] 🎯 Auto-centering map on receiver: ${deviceId}`);
            map.setView(position, 13);
            mapCenteredOnReceiver = true;
        }
        // ✅ FIX: Always recreate geofence when receiver is online & circle is missing
        _lastReceiverPosition = position;
        if (isOnline && !receiverGeofence) {
            console.log('[MAP] ✅ Recreating receiver geofence (was removed during transient offline)');
            createReceiverGeofence(position);
        }
    }

    if (window.deviceMarkers[deviceId]) {
        const marker = window.deviceMarkers[deviceId];
        const currentPos = marker.getLatLng();

        // Smooth-animate to new position if it changed
        if (currentPos.lat !== lat || currentPos.lng !== lng) {
            try {
                _animateMarkerMove(marker, position, 600);
                console.log(`[MAP] 📍 Animating ${deviceId} → [${lat.toFixed(4)}, ${lng.toFixed(4)}]`);

                // Update receiver geofence position
                if (deviceType === 'receiver' && receiverGeofence) {
                    receiverGeofence.setLatLng(position);
                }
            } catch(e) {
                console.warn(`[MAP] ✗ Failed to update marker for ${deviceId}:`, e);
            }
        }

        // Update color/opacity based on online status + SOS/geofence
        marker.setStyle(_markerStyle(deviceType, isOnline, sosStatus, geofenceBreach));

        // Update popup content
        try { marker.getPopup().setContent(getMarkerInfoContent(deviceId, data)); } catch(e) {}

    } else {
        // Create new circle marker
        try {
            const marker = L.circleMarker(position, {
                ..._markerStyle(deviceType, isOnline, sosStatus, geofenceBreach),
                zIndexOffset: deviceType === 'receiver' ? 1000 : 0
            }).addTo(map);

            marker.bindPopup(getMarkerInfoContent(deviceId, data));
            window.deviceMarkers[deviceId] = marker;

            console.log(`[MAP] ✓ Created circle marker for ${deviceId} (${deviceType}) at [${lat.toFixed(4)}, ${lng.toFixed(4)}]`);
        } catch(e) {
            console.error(`[MAP] ✗ Failed to create marker for ${deviceId}:`, e);
        }
    }
}

// ============================================
// AUTO-GEOFENCE FOR RECEIVER (1500M RADIUS)
// ============================================
function createReceiverGeofence(position) {
    // Remove old receiver geofence if exists
    if (receiverGeofence) {
        map.removeLayer(receiverGeofence);
        console.log('[MAP] 🗑️  Removed old receiver geofence');
    }
    
    // Create 1500m circle around receiver
    receiverGeofence = L.circle(position, {
        radius: 1500,  // ✅ 1500m = 1.5km
        color: '#9C27B0',  // Purple for receiver geofence
        fillColor: '#9C27B0',
        fillOpacity: 0.1,
        weight: 2,
        dashArray: '5, 10',  // Dashed line to distinguish from user geofences
        interactive: false  // ✅ Can't be selected/deleted
    });
    // Only add to map if zone is currently visible
    if (receiverZoneVisible) receiverGeofence.addTo(map);
    
    console.log('[MAP] ✓ Created 2.5km receiver geofence at', position);
}

// ✅ Remove receiver geofence if receiver goes offline
function removeReceiverGeofence() {
    if (receiverGeofence) {
        map.removeLayer(receiverGeofence);
        receiverGeofence = null;
        console.log('[MAP] 🗑️  Removed receiver geofence (receiver offline)');
    }
}

// ✅ Leaflet control button to show/hide receiver zone
let _receiverZoneToggleAdded = false;
function addReceiverZoneToggle() {
    if (_receiverZoneToggleAdded) return;
    _receiverZoneToggleAdded = true;

    const ReceiverZoneControl = L.Control.extend({
        options: { position: 'bottomright' },
        onAdd: function() {
            const div = L.DomUtil.create('div', 'leaflet-bar leaflet-control receiver-zone-toggle');
            div.title = 'Toggle Receiver Zone';
            div.innerHTML = '📡';
            div.style.cssText = 'cursor:pointer;width:32px;height:32px;line-height:32px;text-align:center;background:white;font-size:16px;border-radius:4px;';
            L.DomEvent.disableClickPropagation(div);
            L.DomEvent.on(div, 'click', function() {
                receiverZoneVisible = !receiverZoneVisible;
                if (receiverGeofence) {
                    if (receiverZoneVisible) map.addLayer(receiverGeofence);
                    else map.removeLayer(receiverGeofence);
                }
                div.style.opacity = receiverZoneVisible ? '1' : '0.4';
                div.title = receiverZoneVisible ? 'Hide Receiver Zone' : 'Show Receiver Zone';
            });
            return div;
        }
    });
    new ReceiverZoneControl().addTo(map);
}

// ============================================
// TELEMETRY POLLING (ENHANCED WITH RECEIVER GEOFENCE HANDLING)
// ============================================
async function updateTelemetryData() {
    try {
        const response = await fetch('/api/telemetry');
        const result = await response.json();

        if (!result || !result.success || !Array.isArray(result.telemetry)) {
            console.log('[TELEMETRY] No data received - marking all offline');
            Object.keys(window.deviceMarkers || {}).forEach(id => {
                if (window.deviceMarkers[id]) {
                    const dt = (window.latestTelemetry[id] || {}).device_type || 'unknown';
                    window.deviceMarkers[id].setStyle(_markerStyle(dt, false, null, false));
                }
            });
            updateAllDeviceStatusUI();
            // ✅ FIX: Don't remove geofence on a single failed fetch — use grace counter
            _receiverOfflineCount++;
            if (_receiverOfflineCount >= _RECEIVER_OFFLINE_GRACE && receiverGeofence) {
                removeReceiverGeofence();
            }
            return;
        }

        checkForSOSAlerts(result);

        const seen = new Set();
        const onlineDevices = new Set();
        let receiverOnline = false;

        result.telemetry.forEach(telem => {
            const id = telem.device_id;
            const data = telem.data || {};
            const timestamp = telem.timestamp || data.timestamp;
            const online = _isTelemetryOnline({ ...data, timestamp });
            
            seen.add(id);
            
            if (online) {
                onlineDevices.add(id);
                window.latestTelemetry[id] = data;
                
                if (data.device_type === 'receiver') {
                    receiverOnline = true;
                    _receiverOfflineCount = 0; // ✅ Reset grace counter when receiver is online
                }
                
                updateDeviceDisplay(id, data, true);
                updateDeviceMarker(id, data);
            } else {
                if (window.deviceMarkers && window.deviceMarkers[id]) {
                    window.deviceMarkers[id].setStyle(_markerStyle(data.device_type || 'unknown', false, data.sos_status, data.geofence_breach));
                }
                updateDeviceDisplay(id, data, false);
            }
        });

        // ✅ FIX: Use grace counter instead of removing circle on first offline detection
        if (!receiverOnline) {
            _receiverOfflineCount++;
            if (_receiverOfflineCount >= _RECEIVER_OFFLINE_GRACE && receiverGeofence) {
                console.log(`[TELEMETRY] Receiver offline ${_receiverOfflineCount} consecutive polls — removing geofence`);
                removeReceiverGeofence();
            }
        } else {
            _receiverOfflineCount = 0;
        }

        // For devices no longer in telemetry, show gray "last known" markers
        Object.keys(window.deviceMarkers || {}).forEach(deviceId => {
            if (!seen.has(deviceId) && !_displayedUnknownAlerts.has(deviceId)) {
                // Instead of removing, dim the marker to gray (last known position)
                const dt = (window.latestTelemetry[deviceId] || {}).device_type || 'unknown';
                window.deviceMarkers[deviceId].setStyle({
                    radius: 8,
                    color: '#555',
                    fillColor: '#444',
                    fillOpacity: 0.35,
                    weight: 1,
                    opacity: 0.5
                });
                // Update popup to show "Last Known"
                try {
                    window.deviceMarkers[deviceId].getPopup().setContent(
                        `<div style="font-size:12px;color:#888"><b>${deviceId}</b><br><span style="color:#f44336">⚫ Offline — Last Known Location</span></div>`
                    );
                } catch(e) {}
            }
        });

        // Also fetch last-known locations for devices that have NO marker at all
        _loadLastKnownLocations(seen);

        // Update summary cards with latest counts
        if (typeof window.updateSummaryCards === 'function') {
            const sosAlerts = result.active_sos_alerts || [];
            const unknownSOS = result.unknown_sos_alerts || [];
            window.updateSummaryCards({
                total: seen.size,
                active: onlineDevices.size,
                sos: sosAlerts.length + unknownSOS.length
            });
        }

        console.log(`[TELEMETRY] ✓ ${onlineDevices.size} online / ${seen.size} total devices`);

    } catch (error) {
        console.error('[TELEMETRY] ✗ Failed to fetch telemetry:', error);
    }
}

// ── Last Known Locations — re-fetch periodically so markers survive refresh ──
let _lastKnownFetchedAt = 0;
const _LAST_KNOWN_INTERVAL_MS = 5000; // re-fetch every 5s
async function _loadLastKnownLocations(seenDevices) {
    const now = Date.now();
    if (now - _lastKnownFetchedAt < _LAST_KNOWN_INTERVAL_MS) return;
    _lastKnownFetchedAt = now;
    try {
        const resp = await fetch('/api/devices/last-known-locations');
        const data = await resp.json();
        if (!data.success || !data.locations) return;

        data.locations.forEach(loc => {
            const did = loc.device_id;
            // Skip if currently online (already has live marker)
            if (seenDevices.has(did)) return;

            const lat = parseFloat(loc.latitude);
            const lng = parseFloat(loc.longitude);
            if (isNaN(lat) || isNaN(lng) || lat === 0 || lng === 0) return;

            const devType = loc.device_type || 'unknown';
            const lastSeenStr = loc.last_seen ? new Date(loc.last_seen).toLocaleString() : 'Unknown';
            const popupContent =
                `<div style="font-size:12px;color:#888">` +
                `<b>${did}</b> (${devType})<br>` +
                `<span style="color:#f44336">\u26ab Offline \u2014 Last Known Location</span><br>` +
                `<small>Last seen: ${lastSeenStr}</small><br>` +
                `<small>Bat: ${loc.battery_percent || '?'}%</small>` +
                `</div>`;

            // Update existing marker position & style
            if (window.deviceMarkers && window.deviceMarkers[did]) {
                const m = window.deviceMarkers[did];
                m.setLatLng([lat, lng]);
                m.setStyle(_markerStyle(devType, false, null, false));
                try { m.getPopup().setContent(popupContent); } catch(e) {}
                return;
            }

            // Create gray offline marker
            const marker = L.circleMarker([lat, lng], {
                ..._markerStyle(devType, false, null, false),
                radius: 7
            }).addTo(map);

            marker.bindPopup(popupContent);

            if (!window.deviceMarkers) window.deviceMarkers = {};
            window.deviceMarkers[did] = marker;
            console.log(`[MAP] \ud83d\udc7b Ghost marker for offline ${did} (${devType}) at [${lat.toFixed(4)}, ${lng.toFixed(4)}]`);

            // If offline receiver, restore its geofence from last known
            if (devType === 'receiver') {
                const pos = L.latLng(lat, lng);
                _lastReceiverPosition = pos;
                if (!mapCenteredOnReceiver) {
                    map.setView(pos, 13);
                    mapCenteredOnReceiver = true;
                }
                if (!receiverGeofence) {
                    createReceiverGeofence(pos);
                }
            }
        });
    } catch (e) {
        console.warn('[MAP] Failed to load last known locations:', e);
    }
}

// Simplified marker popup — Device ID, Name, Status only
function getMarkerInfoContent(deviceId, data) {
    const isOnline = _isTelemetryOnline(data);
    const deviceType = data.device_type || 'unknown';
    const sosStatus = data.sos_status || 'Idle';
    const geofenceBreach = data.geofence_breach || false;
    const deviceName = data.device_name || '';

    // Determine status text and color
    let statusText, statusColor, statusIcon;
    if (!isOnline) {
        statusText = 'Offline'; statusColor = '#888'; statusIcon = '🔴';
    } else if (sosStatus === 'Active' || sosStatus === 'Emergency') {
        statusText = 'SOS ACTIVE'; statusColor = '#F44336'; statusIcon = '🚨';
    } else if (sosStatus === 'Geofence' || geofenceBreach) {
        statusText = 'Outside Geofence'; statusColor = '#FF9800'; statusIcon = '⚠️';
    } else {
        statusText = 'Online'; statusColor = '#4CAF50'; statusIcon = '🟢';
    }

    const typeEmoji = deviceType === 'receiver' ? '📡' : '🦺';

    return `
        <div style="padding:8px;min-width:140px;font-family:inherit;">
            <div style="font-size:15px;font-weight:700;color:#2196F3;margin-bottom:4px;">
                ${typeEmoji} ${deviceId}
            </div>
            ${deviceName ? `<div style="font-size:12px;color:#8393a7;margin-bottom:4px;">${deviceName}</div>` : ''}
            <div style="font-size:13px;font-weight:600;color:${statusColor};">
                ${statusIcon} ${statusText}
            </div>
        </div>
    `;
}

function focusDeviceOnMap(deviceId) {
    if (!window.map || !window.deviceMarkers || !window.deviceMarkers[deviceId]) {
        console.warn(`[MAP] Cannot focus on ${deviceId} - marker not found`);
        return;
    }
    
    const marker = window.deviceMarkers[deviceId];
    map.setView(marker.getLatLng(), 15);
    marker.openPopup();
    console.log(`[MAP] 🎯 Focused on device: ${deviceId}`);
}

// ============================================
// LOCATION HISTORY TOGGLE ON MAP
// ============================================
async function toggleLocationHistory(deviceId, btn) {
    const isVisible = !!_locationHistoryVisible[deviceId];

    if (isVisible) {
        // Hide — remove polyline & trail markers
        const layers = _locationHistoryLayers[deviceId];
        if (layers) {
            if (layers.polyline) map.removeLayer(layers.polyline);
            (layers.markers || []).forEach(m => map.removeLayer(m));
        }
        delete _locationHistoryLayers[deviceId];
        _locationHistoryVisible[deviceId] = false;
        if (btn) {
            btn.textContent = '📍 Toggle Trail';
            btn.classList.remove('trail-active');
        }
        console.log(`[TRAIL] ✓ Hidden trail for ${deviceId}`);
        return;
    }

    // Show — fetch from backend and draw
    if (btn) {
        btn.textContent = '⏳ Loading...';
        btn.disabled = true;
    }
    try {
        const resp = await fetch(`/api/location-history/${deviceId}?limit=200`);
        const data = await resp.json();
        if (!data.success || !data.points || data.points.length === 0) {
            showToast(`No location history for ${deviceId}`, 'warning');
            if (btn) { btn.textContent = '📍 Toggle Trail'; btn.disabled = false; }
            return;
        }

        const pts = data.points
            .filter(p => p.latitude && p.longitude)
            .map(p => [parseFloat(p.latitude), parseFloat(p.longitude)]);

        if (pts.length === 0) {
            showToast(`No valid GPS points for ${deviceId}`, 'warning');
            if (btn) { btn.textContent = '📍 Toggle Trail'; btn.disabled = false; }
            return;
        }

        // Draw polyline
        const polyline = L.polyline(pts, {
            color: '#00BCD4',
            weight: 3,
            opacity: 0.7,
            dashArray: '6, 8',
            lineJoin: 'round'
        }).addTo(map);

        // Draw small circle markers at each point
        const markers = pts.map((p, i) => {
            const isFirst = i === 0;
            const isLast = i === pts.length - 1;
            const m = L.circleMarker(p, {
                radius: isFirst || isLast ? 5 : 2.5,
                color: isLast ? '#4CAF50' : (isFirst ? '#FF9800' : '#00BCD4'),
                fillColor: isLast ? '#4CAF50' : (isFirst ? '#FF9800' : '#00BCD4'),
                fillOpacity: 0.8,
                weight: 1
            }).addTo(map);
            const pt = data.points.filter(pp => pp.latitude && pp.longitude)[i];
            const ts = pt && pt.timestamp ? new Date(pt.timestamp).toLocaleString() : '';
            m.bindTooltip(`${isFirst ? 'Start' : isLast ? 'Latest' : ''} ${ts}`, { direction: 'top' });
            return m;
        });

        _locationHistoryLayers[deviceId] = { polyline, markers };
        _locationHistoryVisible[deviceId] = true;

        // Fit map to trail
        map.fitBounds(polyline.getBounds(), { padding: [40, 40] });

        if (btn) {
            btn.textContent = '📍 Hide Trail';
            btn.classList.add('trail-active');
            btn.disabled = false;
        }
        console.log(`[TRAIL] ✓ Showing ${pts.length} points for ${deviceId}`);
    } catch (e) {
        console.error(`[TRAIL] Failed to load history for ${deviceId}:`, e);
        showToast(`Failed to load trail for ${deviceId}`, 'error');
        if (btn) { btn.textContent = '📍 Toggle Trail'; btn.disabled = false; }
    }
}

// ============================================
// WEBSOCKET (OPTIONAL)
// ============================================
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

// ============================================
// SOS ALERT NOTIFICATIONS (INTEGRATED INTO DEVICE ITEMS)
// ============================================

let nearestResponders = {}; // Cache nearest responders per device
let allNearbyHotlines = {}; // Cache all nearby hotlines per alert
let selectedHotline = null; // Currently selected hotline
let hotlineMarkers = []; // Map markers for hotlines

// ✅ Track which alerts have already sent SMS
let sentSMSAlerts = new Set();

// ✅ Track displayed unknown alerts to avoid rebuilding every poll cycle
let _displayedUnknownAlerts = new Set();
let _unknownHotlinesLoaded = new Set();

// ✅ Track response state to show popup only once per transition
let _lastResponseState = {}; // alertId -> { responding: bool, declinedCount: number }

async function checkForSOSAlerts(data) {
    const sosAlerts = data.active_sos_alerts || [];
    const unknownAlerts = data.unknown_sos_alerts || [];
    const sosCount = data.sos_count || 0;
    const telemetry = data.telemetry || [];
    
    console.log(`\n${'='.repeat(70)}`);
    console.log(`[SOS CHECK] ${new Date().toLocaleTimeString()}`);
    console.log(`${'='.repeat(70)}`);
    console.log(`[SOS] Database alerts: ${sosCount}`);
    console.log(`[SOS] Unknown alerts: ${unknownAlerts.length}`);
    console.log(`[SOS] Telemetry entries: ${telemetry.length}`);
    
    if (sosAlerts.length > 0) {
        console.log(`[SOS] 🚨 ACTIVE ALERTS FROM DATABASE:`);
        sosAlerts.forEach(alert => {
            console.log(`  • ${alert.device_id} - Alert ID: ${alert._id}`);
        });
    }
    
    const devicesWithSOS = new Set();
    
    // ✅ STEP 1: Check telemetry for ACTIVE SOS status (source of truth)
    const currentSOSDevices = new Map(); // device_id -> telemetry data
    
    telemetry.forEach(t => {
        const deviceId = t.device_id;
        const data = t.data || {};
        const sosStatus = data.sos_status || data.so || 'Idle';
        
        // ✅ ONLY add if SOS is ACTUALLY Active in current telemetry
        if (sosStatus === 'Active' || sosStatus === 'Emergency') {
            currentSOSDevices.set(deviceId, t);
            devicesWithSOS.add(deviceId);
            console.log(`[SOS] 🚨 Device ${deviceId} has SOS ACTIVE in telemetry (status: ${sosStatus})`);
        } else {
            console.log(`[SOS] ✅ Device ${deviceId} has SOS Idle in telemetry - ignoring`);
        }
    });
    
    // ✅ STEP 2: Cross-check database alerts with current telemetry
    sosAlerts.forEach(alert => {
        const deviceId = alert.device_id;
        
        // ✅ CRITICAL: Only use database alert if telemetry CONFIRMS SOS is still active
        if (currentSOSDevices.has(deviceId)) {
            devicesWithSOS.add(deviceId);
            console.log(`[SOS] ✓ Database alert for ${deviceId} confirmed by telemetry`);
        } else {
            console.log(`[SOS] ⚠️  Database alert for ${deviceId} exists but telemetry shows Idle - IGNORING`);
            // ✅ AUTO-RESOLVE stale alert
            resolveStaleAlert(alert._id, deviceId);
        }
    });
    
    // ✅ STEP 3: Only clear SOS UI from devices NO LONGER in SOS (preserves scroll position)
    document.querySelectorAll('.device-table-row.sos-active').forEach(item => {
        const itemDeviceId = item.getAttribute('data-device-id');
        if (!devicesWithSOS.has(itemDeviceId)) {
            item.classList.remove('sos-active');
            const banner = item.querySelector('.sos-device-banner');
            if (banner) banner.remove();
            const responder = item.querySelector('.nearest-responder');
            if (responder) responder.remove();
            console.log(`[SOS] 🧹 Cleared SOS UI for resolved device: ${itemDeviceId}`);
        }
    });
    
    if (devicesWithSOS.size > 0) {
        console.log(`[SOS] Total devices with CONFIRMED SOS: ${devicesWithSOS.size}`);
        
        // Process each device with SOS
        for (const deviceId of devicesWithSOS) {
            // Find corresponding alert (if exists)
            const alert = sosAlerts.find(a => a.device_id === deviceId);
            
            // If no alert but SOS is active in telemetry, create a synthetic alert
            let alertToUse = alert;
            if (!alertToUse) {
                const deviceTelem = currentSOSDevices.get(deviceId);
                if (deviceTelem) {
                    const d = deviceTelem.data || {};
                    alertToUse = {
                        _id: 'synthetic_' + deviceId,
                        device_id: deviceId,
                        latitude: d.gps?.latitude || d.lt || 0,
                        longitude: d.gps?.longitude || d.ln || 0,
                        battery: d.battery?.percent || d.bp || 0,
                        timestamp: new Date().toISOString(),
                        synthetic: true  // Flag to indicate it's from telemetry
                    };
                    console.log(`[SOS] Created synthetic alert for ${deviceId} from telemetry`);
                }
            }
            
            if (alertToUse) {
                // ✅ Store alert ID for SOS card false alarm button
                _sosAlertIdMap[deviceId] = alertToUse._id;

                // Load nearby hotlines
                await loadNearbyHotlines(alertToUse);
                
                // Find nearest responder
                if (!nearestResponders[deviceId]) {
                    await findNearestResponder(alertToUse);
                }
                
                // ❌ AUTO-SEND DISABLED — SMS should only be sent manually via the "Send SMS" button
                // Auto-send was causing repeated SMS on every page refresh/reconnect
                // const alertKey = alertToUse._id || `synthetic_${deviceId}`;
                // if (!sentSMSAlerts.has(alertKey)) {
                //     await autoSendEmergencySMS(deviceId, alertToUse, nearestResponders[deviceId]);
                //     sentSMSAlerts.add(alertKey);
                // }
                
                // ✅ Only build SOS UI if not already displayed (preserves scroll position)
                const deviceRow = document.querySelector(`[data-device-id="${deviceId}"]`);
                if (deviceRow && !deviceRow.classList.contains('sos-active')) {
                    showSOSInDeviceItem(deviceId, alertToUse, nearestResponders[deviceId]);
                }
            }
        }
    } else {
        nearestResponders = {}; // Clear cache
        allNearbyHotlines = {}; // Clear hotlines cache
        clearHotlineMarkers();
        console.log('[SOS] ✅ No active SOS alerts');
    }
    
    // ✅ CHECK HOTLINE RESPONSE STATE — show popup on dashboard when hotline responds or declines
    sosAlerts.forEach(alert => {
        const alertId = alert._id;
        const isResponding = alert.emergency_responding || false;
        const responderName = alert.responder_name || '';
        const declinedList = alert.declined_responders || [];
        const declinedCount = declinedList.length;
        const eState = alert.emergency_state || 'SOS_TRIGGERED';
        const notifiedName = alert.notified_hotline_name || '';
        const prev = _lastResponseState[alertId] || { responding: false, declinedCount: 0, state: '', notified: '' };
        
        // Hotline just started responding (transition: false -> true)
        if (isResponding && !prev.responding) {
            _showResponsePopup('responding', responderName, alert.device_id);
        }
        
        // New decline detected (count increased)
        if (declinedCount > prev.declinedCount) {
            const latestDecline = declinedList[declinedList.length - 1];
            _showResponsePopup('declined', latestDecline ? latestDecline.name : 'A hotline', alert.device_id);
        }
        
        // Refresh the SOS banner if state/hotline data changed (updates tracker + badge in-place)
        const stateChanged = eState !== prev.state || declinedCount !== prev.declinedCount || notifiedName !== prev.notified || (isResponding && !prev.responding);
        if (stateChanged) {
            const deviceRow = document.querySelector(`[data-device-id="${alert.device_id}"]`);
            if (deviceRow) {
                const oldBanner = deviceRow.querySelector('.sos-device-banner');
                if (oldBanner) {
                    // Rebuild banner with updated data
                    oldBanner.remove();
                    // Re-insert using a temporary showSOSBanner approach
                    _refreshSOSBanner(deviceRow, alert);
                }
            }
        }
        
        _lastResponseState[alertId] = { responding: isResponding, declinedCount: declinedCount, state: eState, notified: notifiedName };
    });
    
    // ✅ HANDLE UNKNOWN SOS ALERTS (from unregistered devices) — STABLE DOM, no flicker
    const unknownSOSSection = document.getElementById('unknownSOSSection');
    const unknownSOSList = document.getElementById('unknownSOSList');
    
    if (unknownAlerts && unknownAlerts.length > 0) {
        unknownSOSSection.style.display = 'block';
        
        // Build set of current alert device IDs
        const currentUnknownIds = new Set(unknownAlerts.map(a => a.device_id));
        
        // Remove cards for alerts that are no longer active
        _displayedUnknownAlerts.forEach(devId => {
            if (!currentUnknownIds.has(devId)) {
                const old = document.getElementById(`unreg-${devId}`);
                if (old) old.remove();
                _displayedUnknownAlerts.delete(devId);
                _unknownHotlinesLoaded.delete(devId);
            }
        });
        
        unknownAlerts.forEach(alert => {
            const existingCard = document.getElementById(`unreg-${alert.device_id}`);
            
            if (existingCard) {
                // ── UPDATE existing card in-place (no DOM rebuild, no flicker) ──
                const lat = typeof alert.latitude  === 'number' ? alert.latitude.toFixed(5)  : (alert.latitude  || '—');
                const lng = typeof alert.longitude === 'number' ? alert.longitude.toFixed(5) : (alert.longitude || '—');
                const battery = alert.battery_percent ?? alert.battery ?? 0;
                const satCnt  = alert.satellite_count ?? 0;
                const fixSt   = alert.fix_status || 'No Fix';
                const lastUpd = alert.last_update
                    ? new Date(alert.last_update).toLocaleTimeString()
                    : (alert.timestamp ? new Date(alert.timestamp).toLocaleString() : '—');
                
                const chips = existingCard.querySelectorAll('.unreg-chip-val');
                if (chips[0]) chips[0].textContent = lat !== '—' ? lat + ', ' + lng : 'No Fix';
                if (chips[1]) { chips[1].textContent = `${satCnt} (${fixSt})`; chips[1].className = `unreg-chip-val ${satCnt >= 4 ? 'val-ok' : satCnt > 0 ? 'val-warn' : 'val-err'}`; }
                if (chips[3]) chips[3].textContent = `${battery}%${alert.battery_charging ? ' ⚡' : ''}`;
                if (chips[4]) chips[4].textContent = lastUpd;
                
                if (alert.latitude && alert.longitude) {
                    updateDeviceMarker(alert.device_id, {
                        gps: { latitude: alert.latitude, longitude: alert.longitude },
                        sos_status: 'Active',
                        battery: { percent: alert.battery || 0 }
                    });
                }
                return; // Skip full card creation
            }
            
            // ── FIRST TIME: create the card ──
            const item = document.createElement('div');
            item.className = 'device-table-row unknown-sos unreg-card';
            item.id = `unreg-${alert.device_id}`;

            const lat     = typeof alert.latitude  === 'number' ? alert.latitude.toFixed(5)  : (alert.latitude  || '—');
            const lng     = typeof alert.longitude === 'number' ? alert.longitude.toFixed(5) : (alert.longitude || '—');
            const battery = alert.battery_percent ?? alert.battery ?? 0;
            const satCnt  = alert.satellite_count ?? 0;
            const gsmDbm  = alert.gsm_signal_dbm  != null ? `${alert.gsm_signal_dbm} dBm` : '—';
            const fixSt   = alert.fix_status || 'No Fix';
            const lastUpd = alert.last_update
                ? new Date(alert.last_update).toLocaleTimeString()
                : (alert.timestamp ? new Date(alert.timestamp).toLocaleString() : '—');
            const hasKey  = !!alert.access_key;

            item.innerHTML = `
                <div class="sos-device-banner unknown-banner">
                    <span class="unreg-blink">🚨</span>
                    UNREGISTERED DEVICE — SOS ACTIVE
                </div>

                <div class="unreg-header">
                    <span class="unreg-id">⚠️ ${alert.device_id}</span>
                    <span class="unreg-tag">UNREGISTERED</span>
                </div>

                <div class="unreg-info-grid">
                    <div class="unreg-chip">
                        <span class="unreg-chip-label">📍 GPS</span>
                        <span class="unreg-chip-val">${lat !== '—' ? lat + ', ' + lng : 'No Fix'}</span>
                    </div>
                    <div class="unreg-chip">
                        <span class="unreg-chip-label">🛰️ Satellites</span>
                        <span class="unreg-chip-val ${satCnt >= 4 ? 'val-ok' : satCnt > 0 ? 'val-warn' : 'val-err'}">${satCnt} (${fixSt})</span>
                    </div>
                    <div class="unreg-chip">
                        <span class="unreg-chip-label">📶 GSM Signal</span>
                        <span class="unreg-chip-val">${gsmDbm}</span>
                    </div>
                    <div class="unreg-chip">
                        <span class="unreg-chip-label">🔋 Battery</span>
                        <span class="unreg-chip-val">${battery}%${alert.battery_charging ? ' ⚡' : ''}</span>
                    </div>
                    <div class="unreg-chip" style="grid-column: 1/-1;">
                        <span class="unreg-chip-label">🕐 Last Update</span>
                        <span class="unreg-chip-val">${lastUpd}</span>
                    </div>
                </div>

                <div class="unreg-action-bar">
                    <button class="unreg-btn unreg-btn-map"
                            onclick="focusDeviceOnMap('${alert.device_id}')">
                        📍 Show on Map
                    </button>
                    <button class="unreg-btn unreg-btn-false-alarm"
                            data-alert-id="${alert._id}" data-device-id="${alert.device_id}">
                        ⚠️ False Alarm
                    </button>
                </div>

                <div class="unreg-responders" id="unreg-responders-${alert.device_id}"></div>

                <div class="unreg-notice">
                    ℹ️ Device is <strong>not registered</strong> to any account — emergency signal accepted automatically
                </div>
            `;
            unknownSOSList.appendChild(item);
            _displayedUnknownAlerts.add(alert.device_id);

            // Attach false alarm button
            const falseAlarmBtn = item.querySelector('.unreg-btn-false-alarm');
            if (falseAlarmBtn) {
                falseAlarmBtn.addEventListener('click', () => {
                    markFalseAlarm(falseAlarmBtn.getAttribute('data-alert-id'), falseAlarmBtn.getAttribute('data-device-id'));
                });
            }
            
            // Add map marker
            if (alert.latitude && alert.longitude) {
                updateDeviceMarker(alert.device_id, {
                    gps: { latitude: alert.latitude, longitude: alert.longitude },
                    sos_status: 'Active',
                    battery: { percent: alert.battery || 0 }
                });
            }

            // ✅ Load hotlines ONCE per device (skip on subsequent polls)
            if (alert.latitude && alert.longitude && !_unknownHotlinesLoaded.has(alert.device_id)) {
                _unknownHotlinesLoaded.add(alert.device_id);
                (async () => {
                    try {
                        await loadNearbyHotlines(alert);
                        await findNearestResponder(alert);

                        const allHotlines = allNearbyHotlines[alert._id] || [];
                        const topResponders = allHotlines.slice(0, 3);
                        const responderContainer = document.getElementById(`unreg-responders-${alert.device_id}`);
                        if (!responderContainer) return;

                        if (topResponders.length === 0) {
                            responderContainer.innerHTML = `
                                <div style="padding:12px;background:#FFF3CD;border-radius:8px;color:#856404;margin-top:8px;font-size:13px;">
                                    <strong>⚠️ No hotlines configured</strong><br>
                                    Add emergency hotlines in <strong>Settings > Hotlines</strong>.
                                </div>`;
                            return;
                        }

                        const cards = topResponders.map((hotline, index) => {
                            const distText = hotline.distance < 1
                                ? `${hotline.distance_meters}m away`
                                : `${hotline.distance.toFixed(2)}km away`;
                            const rankEmoji = index === 0 ? '🥇' : index === 1 ? '🥈' : '🥉';
                            const phone = hotline.phone || hotline.hotline || 'N/A';
                            return `
                                <div class="responder-card ${index === 0 ? 'nearest' : ''}" data-responder-index="${index}">
                                    <div class="responder-rank">${rankEmoji}</div>
                                    <div class="responder-content">
                                        <div class="responder-name">${hotline.name}</div>
                                        <div class="responder-details">
                                            ${hotline.category ? `<span class="hotline-category">${hotline.category}</span>` : ''}
                                            ${hotline.location || 'N/A'}<br>
                                            📞 ${phone}
                                        </div>
                                        <div class="responder-distance">📏 ${distText}</div>
                                    </div>
                                    <button class="sos-btn-send"
                                            data-device-id="${alert.device_id}"
                                            data-alert-id="${alert._id}"
                                            data-responder-index="${index}"
                                            data-responder-name="${hotline.name}"
                                            data-responder-phone="${phone}">
                                        <span class="btn-icon">📱</span>
                                        <span class="btn-text">Send SMS</span>
                                    </button>
                                </div>`;
                        }).join('');

                        responderContainer.innerHTML = `
                            <div class="nearest-responder-header" style="margin-top:8px;">
                                🚨 ${topResponders.length} Nearest Emergency Responders
                            </div>
                            <div class="responder-cards-container">${cards}</div>`;

                        // Attach SMS button listeners
                        responderContainer.querySelectorAll('.sos-btn-send').forEach(btn => {
                            btn.addEventListener('click', async (e) => {
                                e.stopPropagation();
                                await sendSMSToResponder(btn,
                                    btn.getAttribute('data-device-id'),
                                    btn.getAttribute('data-alert-id'),
                                    parseInt(btn.getAttribute('data-responder-index')),
                                    btn.getAttribute('data-responder-name'),
                                    btn.getAttribute('data-responder-phone'));
                            });
                        });

                        // Plot hotline markers on map (once)
                        if (allHotlines.length > 0) {
                            plotHotlinesOnMap(allHotlines, alert._id);
                        }
                    } catch (err) {
                        console.error(`[SOS] Failed to load hotlines for unknown device ${alert.device_id}:`, err);
                        _unknownHotlinesLoaded.delete(alert.device_id); // Allow retry next cycle
                    }
                })();
            }
        });
    } else {
        unknownSOSSection.style.display = 'none';
        // Clear tracking when no unknown alerts
        _displayedUnknownAlerts.clear();
        _unknownHotlinesLoaded.clear();
    }
}

// ✅ NEW: Auto-send emergency SMS to your number
async function autoSendEmergencySMS(deviceId, alert, nearestResponder) {
    try {
        // ✅ YOUR PHONE NUMBER - CHANGE THIS TO YOUR ACTUAL NUMBER
        const YOUR_PHONE = "09662695731";
        
        console.log(`[SMS] Auto-sending emergency SMS to ${YOUR_PHONE}`);
        
        // ✅ Use responder_name and responder_phone to trigger simplified format from Flask
        const responderName = nearestResponder ? nearestResponder.name : 'Coast Guard';
        const responderPhone = nearestResponder ? (nearestResponder.phone || nearestResponder.hotline) : 'N/A';
        
        const response = await fetch('/api/sos/send-sms-via-receiver', {
            method: 'POST',
            headers: { 'Content-Type': 'application/json' },
            body: JSON.stringify({
                device_id: deviceId,
                alert_id: alert._id || 'synthetic',
                custom_phone: YOUR_PHONE,  // ✅ Send to your number
                responder_name: responderName,
                responder_phone: responderPhone,
                receiver_id: 'rec01'
            })
        });
        
        const result = await response.json();
        
        if (result.success) {
            console.log(`[SMS] ✅ Emergency SMS sent to ${YOUR_PHONE}`);
            showToast(`📱 Emergency SMS sent to ${YOUR_PHONE}`, 'success');
        } else {
            console.error(`[SMS] ❌ Failed to send SMS:`, result.error);
            showToast(`⚠️ SMS send failed: ${result.error}`, 'warning');
        }
    } catch (error) {
        console.error('[SMS] ✗ Auto-send error:', error);
        showToast(`❌ SMS send error: ${error.message}`, 'error');
    }
}

// ✅ NEW: Auto-resolve stale alerts
async function resolveStaleAlert(alertId, deviceId) {
    if (alertId.startsWith('synthetic_')) {
        // Synthetic alerts don't need database cleanup
        return;
    }
    
    console.log(`[SOS] 🧹 Auto-resolving stale alert ${alertId} for ${deviceId}`);
    
    try {
        const response = await fetch(`/api/sos/auto-resolve/${alertId}`, {
            method: 'POST',
            headers: { 'Content-Type': 'application/json' },
            body: JSON.stringify({ reason: 'SOS status is Idle in telemetry' })
        });
        
        const result = await response.json();
        
        if (result.success) {
            console.log(`[SOS] ✓ Auto-resolved stale alert ${alertId}`);
        } else {
            console.warn(`[SOS] ⚠️  Failed to auto-resolve alert ${alertId}:`, result.error);
        }
    } catch (error) {
        console.error(`[SOS] ✗ Failed to auto-resolve alert ${alertId}:`, error);
    }
}

async function findNearestResponder(alert) {
    try {
        console.log(`[SOS] Finding nearest responder for ${alert.device_id}...`);
        
        const response = await fetch('/api/hotlines');
        const result = await response.json();
        
        if (!result.success || !result.hotlines || result.hotlines.length === 0) {
            console.warn('[SOS] No hotlines found in database');
            nearestResponders[alert.device_id] = null;
            return;
        }
        
        const hotlines = result.hotlines;
        const alertLat = parseFloat(alert.latitude);
        const alertLng = parseFloat(alert.longitude);
        
        if (isNaN(alertLat) || isNaN(alertLng)) {
            console.warn('[SOS] Invalid alert coordinates');
            nearestResponders[alert.device_id] = null;
            return;
        }
        
        let nearest = null;
        let minDistance = Infinity;
        
        for (const hotline of hotlines) {
            if (!hotline.lat || !hotline.lng) continue;
            
            const hotlineLat = parseFloat(hotline.lat);
            const hotlineLng = parseFloat(hotline.lng);
            
            if (isNaN(hotlineLat) || isNaN(hotlineLng)) continue;
            
            const distance = calculateDistance(alertLat, alertLng, hotlineLat, hotlineLng);
            
            if (distance < minDistance) {
                minDistance = distance;
                nearest = {
                    ...hotline,
                    distance: distance,
                    phone: hotline.hotline || hotline.phone || 'N/A'
                };
            }
        }
        
        if (nearest) {
            console.log(`[SOS] ✓ Nearest responder: ${nearest.name} (${nearest.distance.toFixed(2)} km)`);
            nearestResponders[alert.device_id] = nearest;
        } else {
            nearestResponders[alert.device_id] = null;
        }
        
    } catch (error) {
        console.error('[SOS] Failed to find nearest responder:', error);
        nearestResponders[alert.device_id] = null;
    }
}

async function loadNearbyHotlines(alert) {
    try {
        console.log(`[SOS] Loading nearby hotlines for alert ${alert._id}...`);
        
        // Load all hotlines from database
        const response = await fetch('/api/hotlines');
        const result = await response.json();
        
        if (!result.success) {
            console.error(`[SOS] ✗ Failed to load hotlines:`, result.error);
            allNearbyHotlines[alert._id] = [];
            return;
        }
        
        const allHotlines = result.hotlines || [];
        console.log(`[SOS] Found ${allHotlines.length} total hotlines in database`);
        
        // ✅ CRITICAL: Check if hotlines exist
        if (allHotlines.length === 0) {
            console.warn(`[SOS] ⚠️  NO HOTLINES IN DATABASE!`);
            console.warn(`[SOS] Please add hotlines in the Hotlines page first.`);
            allNearbyHotlines[alert._id] = [];
            
            // ✅ Show user-friendly notification
            showToast('⚠️ No emergency hotlines configured. Add hotlines in Settings > Hotlines.', 'error');
            return;
        }
        
        // Calculate distances manually
        const alertLat = parseFloat(alert.latitude);
        const alertLng = parseFloat(alert.longitude);
        
        if (isNaN(alertLat) || isNaN(alertLng)) {
            console.error('[SOS] Invalid alert coordinates');
            allNearbyHotlines[alert._id] = [];
            return;
        }
        
        const hotspotsWithDistance = [];
        
        allHotlines.forEach(hotline => {
            // Handle both 'hotline' and 'phone' field names
            const phone = hotline.hotline || hotline.phone || 'N/A';
            
            if (hotline.lat && hotline.lng) {
                const hotlineLat = parseFloat(hotline.lat);
                const hotlineLng = parseFloat(hotline.lng);
                
                if (!isNaN(hotlineLat) && !isNaN(hotlineLng)) {
                    const distance = calculateDistance(alertLat, alertLng, hotlineLat, hotlineLng);
                    
                    hotspotsWithDistance.push({
                        ...hotline,
                        distance: distance,
                        distance_meters: Math.round(distance * 1000),
                        phone: phone // Normalize field name
                    });
                }
            }
        });
        
        // Sort by distance (nearest first)
        hotspotsWithDistance.sort((a, b) => a.distance - b.distance);
        
        // Store ALL hotlines sorted by distance
        allNearbyHotlines[alert._id] = hotspotsWithDistance;
        
        console.log(`[SOS] ✓ Loaded ${hotspotsWithDistance.length} hotlines with distances for alert ${alert._id}`);
        
        if (hotspotsWithDistance.length > 0) {
            console.log(`[SOS] Nearest: ${hotspotsWithDistance[0].name} at ${hotspotsWithDistance[0].distance.toFixed(2)}km`);
        } else {
            console.warn(`[SOS] ⚠️  No hotlines with valid coordinates found`);
        }
        
    } catch (error) {
        console.error('[SOS] ✗ Failed to load nearby hotlines:', error);
        allNearbyHotlines[alert._id] = [];
    }
}

// ============================================
// HOTLINE MAP MARKERS & HELPERS
// ============================================

// Clear all hotline markers from map
function clearHotlineMarkers() {
    if (hotlineMarkers && hotlineMarkers.length > 0) {
        hotlineMarkers.forEach(marker => {
            if (map && marker) {
                map.removeLayer(marker);
            }
        });
        hotlineMarkers = [];
        console.log('[HOTLINES] ✓ Cleared all hotline markers');
    }
}

// Plot all hotlines on map with numbered markers
function plotHotlinesOnMap(hotlines, alertId) {
    // Clear existing hotline markers first
    clearHotlineMarkers();
    
    if (!hotlines || hotlines.length === 0) {
        console.log('[HOTLINES] No hotlines to plot');
        return;
    }
    
    console.log(`[HOTLINES] Plotting ${hotlines.length} hotlines on map for alert ${alertId}`);
    
    hotlines.forEach((hotline, index) => {
        const lat = parseFloat(hotline.lat);
        const lng = parseFloat(hotline.lng);
        
        if (isNaN(lat) || isNaN(lng)) {
            console.warn(`[HOTLINES] Invalid coordinates for ${hotline.name}`);
            return;
        }
        
        const position = [lat, lng];
        const rank = index + 1;
        const rankEmoji = index === 0 ? '🥇' : index === 1 ? '🥈' : index === 2 ? '🥉' : `#${rank}`;
        
        // Create custom marker icon with rank number
        const icon = L.divIcon({
            html: `
                <div class="hotline-marker ${index < 3 ? 'top-three' : ''}">
                    <div class="marker-number">${rank}</div>
                    <div class="marker-emoji">🚑</div>
                </div>
            `,
            className: 'hotline-marker-wrapper',
            iconSize: [40, 50],
            iconAnchor: [20, 50],
            popupAnchor: [0, -50]
        });
        
        const marker = L.marker(position, { 
            icon: icon,
            zIndexOffset: 2000 - index  // Higher rank = higher z-index
        }).addTo(map);
        
        // Create popup content
        const distanceText = hotline.distance < 1 
            ? `${hotline.distance_meters}m away`
            : `${hotline.distance.toFixed(2)}km away`;
        
        const phone = hotline.phone || hotline.hotline || 'N/A';
        
        marker.bindPopup(`
            <div style="padding: 12px; min-width: 220px;">
                <h3 style="margin: 0 0 8px 0; font-size: 16px; color: #F44336;">
                    ${rankEmoji} ${hotline.name}
                </h3>
                <div style="font-size: 13px; line-height: 1.8;">
                    ${hotline.category ? `<div><strong>Type:</strong> ${hotline.category}</div>` : ''}
                    <div><strong>Location:</strong> ${hotline.location || 'N/A'}</div>
                    <div><strong>Phone:</strong> <a href="tel:${phone}">${phone}</a></div>
                    <div><strong>Distance:</strong> <span style="color: #F44336; font-weight: bold;">${distanceText}</span></div>
                </div>
            </div>
        `);
        
        // Store marker reference
        hotlineMarkers.push(marker);
        
        console.log(`[HOTLINES] ✓ Plotted ${hotline.name} at [${lat}, ${lng}]`);
    });
    
    // Add custom CSS for hotline markers if not already added
    if (!document.getElementById('hotline-marker-styles')) {
        const style = document.createElement('style');
        style.id = 'hotline-marker-styles';
        style.textContent = `
            .hotline-marker-wrapper {
                background: transparent !important;
                border: none !important;
            }
            
            .hotline-marker {
                position: relative;
                width: 40px;
                height: 50px;
                display: flex;
                flex-direction: column;
                align-items: center;
                filter: drop-shadow(0 2px 4px rgba(0,0,0,0.3));
            }
            
            .hotline-marker .marker-number {
                background: #F44336;
                color: white;
                font-weight: bold;
                font-size: 14px;
                width: 24px;
                height: 24px;
                border-radius: 50%;
                display: flex;
                align-items: center;
                justify-content: center;
                border: 2px solid white;
                position: absolute;
                top: -8px;
                right: -8px;
                z-index: 10;
            }
            
            .hotline-marker.top-three .marker-number {
                background: #FF9800;
                animation: pulse-number 2s infinite;
            }
            
            .hotline-marker .marker-emoji {
                font-size: 32px;
                line-height: 1;
            }
            
            @keyframes pulse-number {
                0%, 100% { transform: scale(1); }
                50% { transform: scale(1.1); }
            }
        `;
        document.head.appendChild(style);
    }
}

// Highlight a specific hotline on map (zoom in and pulse)
function highlightHotlineOnMap(hotline) {
    const lat = parseFloat(hotline.lat);
    const lng = parseFloat(hotline.lng);
    
    if (isNaN(lat) || isNaN(lng)) {
        console.warn('[HOTLINES] Invalid coordinates for highlighting');
        return;
    }
    
    // Find the marker for this hotline
    const targetMarker = hotlineMarkers.find(marker => {
        const markerPos = marker.getLatLng();
        return Math.abs(markerPos.lat - lat) < 0.0001 && Math.abs(markerPos.lng - lng) < 0.0001;
    });
    
    if (targetMarker) {
        // Open popup
        targetMarker.openPopup();
        
        // Pulse effect
        const markerElement = targetMarker.getElement();
        if (markerElement) {
            markerElement.style.animation = 'marker-highlight 1s ease-in-out 3';
        }
        
        console.log(`[HOTLINES] ✓ Highlighted ${hotline.name} on map`);
    }
    
    // Add pulse animation CSS if not exists
    if (!document.getElementById('marker-highlight-animation')) {
        const style = document.createElement('style');
        style.id = 'marker-highlight-animation';
        style.textContent = `
            @keyframes marker-highlight {
                0%, 100% { transform: scale(1); }
                50% { transform: scale(1.3); }
            }
        `;
        document.head.appendChild(style);
    }
}

// View SOS alert on map (show victim + all hotlines)
function viewSOSAlert(alertId) {
    console.log(`[SOS] Viewing alert ${alertId} on map`);
    
    // Find the alert
    const allHotlines = allNearbyHotlines[alertId];
    
    if (!allHotlines || allHotlines.length === 0) {
        showToast('No hotlines available for this alert', 'warning');
        return;
    }
    
    // Plot all hotlines
    plotHotlinesOnMap(allHotlines, alertId);
    
    // Fit map to show all hotlines + victim
    const bounds = L.latLngBounds();
    
    // Add victim location to bounds
    const victimMarker = Object.values(window.deviceMarkers || {}).find(marker => {
        // Find marker that matches this alert's device
        return true; // Simplified - you'd match by device_id
    });
    
    if (victimMarker) {
        bounds.extend(victimMarker.getLatLng());
    }
    
    // Add all hotline locations to bounds
    allHotlines.forEach(hotline => {
        if (hotline.lat && hotline.lng) {
            bounds.extend([parseFloat(hotline.lat), parseFloat(hotline.lng)]);
        }
    });
    
    if (bounds.isValid()) {
        map.fitBounds(bounds, { padding: [50, 50] });
        console.log('[SOS] ✓ Map centered on alert and all hotlines');
    }
    
    showToast(`📍 Showing all ${allHotlines.length} emergency responders`, 'info');
}

// Send SMS to responder — uses receiver GSM pipeline
async function sendSMSToResponder(button, deviceId, alertId, responderIndex, responderName, responderPhone) {
    // Disable button and show loading
    button.disabled = true;
    const originalHTML = button.innerHTML;
    button.innerHTML = `<span class="btn-icon">⏳</span><span class="btn-text">Sending...</span>`;
    
    console.log(`[SMS] Manual send: to=${responderPhone}, name=${responderName}, device=${deviceId}, alert=${alertId}`);
    
    try {
        const response = await fetch('/api/sos/send-sms-via-receiver', {
            method: 'POST',
            headers: { 'Content-Type': 'application/json' },
            body: JSON.stringify({
                alert_id: alertId,
                device_id: deviceId,
                responder_name: responderName,
                responder_phone: responderPhone,
                custom_phone: responderPhone,
                receiver_id: 'rec01'
            })
        });
        
        const result = await response.json();
        
        if (result.success) {
            button.innerHTML = `<span class="btn-icon">✅</span><span class="btn-text">Sent!</span>`;
            button.style.background = '#4CAF50';
            
            showToast(`✅ SMS sent to ${responderName}`, 'success');
            
            setTimeout(() => {
                button.innerHTML = originalHTML;
                button.disabled = false;
                button.style.background = '';
            }, 3000);
        } else {
            throw new Error(result.error || 'Failed to send SMS');
        }
    } catch (error) {
        console.error('[SMS] Failed to send:', error);
        button.innerHTML = `<span class="btn-icon">❌</span><span class="btn-text">Failed</span>`;
        button.style.background = '#F44336';
        
        showToast(`❌ Failed to send SMS: ${error.message}`, 'error');
        
        setTimeout(() => {
            button.innerHTML = originalHTML;
            button.disabled = false;
            button.style.background = '';
        }, 3000);
    }
}

// Mark alert as false alarm
async function markFalseAlarm(alertId, deviceId) {
    if (!confirm('Mark this SOS as a false alarm? This will resolve the alert.')) {
        return;
    }
    
    try {
        const response = await fetch(`/api/sos/false-alarm/${alertId}`, {
            method: 'POST',
            headers: { 'Content-Type': 'application/json' },
            body: JSON.stringify({
                device_id: deviceId
            })
        });
        
        const result = await response.json();
        
        if (result.success) {
            showToast('✅ Alert marked as false alarm', 'success');
            
            // Remove SOS UI from device item
            const deviceRow = document.querySelector(`[data-device-id="${deviceId}"]`);
            if (deviceRow) {
                deviceRow.classList.remove('sos-active');
                const banner = deviceRow.querySelector('.sos-device-banner');
                if (banner) banner.remove();
                const responder = deviceRow.querySelector('.nearest-responder');
                if (responder) responder.remove();
            }
            
            // Clear hotline markers
            clearHotlineMarkers();
            
            // Refresh telemetry
            setTimeout(() => updateTelemetryData(), 1000);
        } else {
            throw new Error(result.error || 'Failed to resolve alert');
        }
    } catch (error) {
        console.error('[SOS] Failed to mark false alarm:', error);
        showToast(`❌ Failed: ${error.message}`, 'error');
    }
}

// Show toast notification
function showToast(message, type = 'info') {
    // Remove existing toast
    const existingToast = document.getElementById('toast-notification');
    if (existingToast) {
        existingToast.remove();
    }
    
    const toast = document.createElement('div');
    toast.id = 'toast-notification';
    toast.className = `toast toast-${type}`;
    toast.textContent = message;
    
    document.body.appendChild(toast);
    
    // Trigger animation
    setTimeout(() => toast.classList.add('show'), 10);
    
    // Auto-hide after 4 seconds
    setTimeout(() => {
        toast.classList.remove('show');
        setTimeout(() => toast.remove(), 300);
    }, 4000);
}

// Add toast CSS if not exists
if (!document.getElementById('toast-styles')) {
    const style = document.createElement('style');
    style.id = 'toast-styles';
    style.textContent = `
        .toast {
            position: fixed;
            bottom: 20px;
            right: 20px;
            background: #333;
            color: white;
            padding: 16px 24px;
            border-radius: 8px;
            font-size: 14px;
            font-weight: 500;
            z-index: 10000;
            opacity: 0;
            transform: translateY(20px);
            transition: all 0.3s ease;
            max-width: 400px;
            box-shadow: 0 4px 12px rgba(0,0,0,0.3);
        }
        
        .toast.show {
            opacity: 1;
            transform: translateY(0);
        }
        
        .toast.toast-success {
            background: #4CAF50;
        }
        
        .toast.toast-error {
            background: #F44336;
        }
        
        .toast.toast-warning {
            background: #FF9800;
        }
        
        .toast.toast-info {
            background: #2196F3;
        }
    `;
    document.head.appendChild(style);
}

// ✅ RESPONSE POPUP — shown when a hotline responds or declines from the emergency page
function _showResponsePopup(type, name, deviceId) {
    // Remove existing popup if any
    const existing = document.getElementById('response-popup-overlay');
    if (existing) existing.remove();
    
    const isResponding = (type === 'responding');
    const icon = isResponding ? '✅' : '❌';
    const title = isResponding ? 'HOTLINE RESPONDING' : 'CANNOT RESPOND';
    const message = isResponding
        ? `${name} is responding to the emergency for ${deviceId}.`
        : `${name} cannot respond to the emergency for ${deviceId}. Escalating to next hotline...`;
    const bgColor = isResponding ? '#4CAF50' : '#F44336';
    const borderColor = isResponding ? '#388E3C' : '#C62828';
    
    const overlay = document.createElement('div');
    overlay.id = 'response-popup-overlay';
    overlay.innerHTML = `
        <div class="response-popup-card" style="border-left: 6px solid ${borderColor};">
            <div class="response-popup-icon" style="color: ${bgColor};">${icon}</div>
            <div class="response-popup-title" style="color: ${bgColor};">${title}</div>
            <div class="response-popup-msg">${message}</div>
            <button class="response-popup-close" onclick="this.closest('#response-popup-overlay').remove()">OK</button>
        </div>
    `;
    document.body.appendChild(overlay);
    
    // Also show a toast for redundancy
    showToast(`${icon} ${title}: ${name}`, isResponding ? 'success' : 'warning');
    
    // Auto-dismiss after 8 seconds
    setTimeout(() => {
        const el = document.getElementById('response-popup-overlay');
        if (el) el.remove();
    }, 8000);
}

// ✅ CSS for response popup
if (!document.getElementById('response-popup-styles')) {
    const rpStyle = document.createElement('style');
    rpStyle.id = 'response-popup-styles';
    rpStyle.textContent = `
        #response-popup-overlay {
            position: fixed;
            top: 0; left: 0; right: 0; bottom: 0;
            background: rgba(0,0,0,0.55);
            z-index: 20000;
            display: flex;
            align-items: center;
            justify-content: center;
            animation: rpFadeIn 0.3s ease;
        }
        @keyframes rpFadeIn {
            from { opacity: 0; }
            to { opacity: 1; }
        }
        .response-popup-card {
            background: #1e1e2e;
            border-radius: 16px;
            padding: 32px 40px;
            text-align: center;
            max-width: 420px;
            width: 90%;
            box-shadow: 0 8px 32px rgba(0,0,0,0.5);
        }
        .response-popup-icon {
            font-size: 48px;
            margin-bottom: 12px;
        }
        .response-popup-title {
            font-size: 22px;
            font-weight: 700;
            margin-bottom: 12px;
            letter-spacing: 1px;
        }
        .response-popup-msg {
            color: #ccc;
            font-size: 15px;
            margin-bottom: 24px;
            line-height: 1.5;
        }
        .response-popup-close {
            background: #333;
            color: #fff;
            border: 1px solid #555;
            border-radius: 8px;
            padding: 10px 40px;
            font-size: 15px;
            font-weight: 600;
            cursor: pointer;
            transition: background 0.2s;
        }
        .response-popup-close:hover {
            background: #555;
        }
    `;
    document.head.appendChild(rpStyle);
}

function calculateDistance(lat1, lon1, lat2, lon2) {
    const R = 6371;
    const dLat = toRadians(lat2 - lat1);
    const dLon = toRadians(lon2 - lon1);
    
    const a = Math.sin(dLat / 2) * Math.sin(dLat / 2) +
              Math.cos(toRadians(lat1)) * Math.cos(toRadians(lat2)) *
              Math.sin(dLon / 2) * Math.sin(dLon / 2);
    
    const c = 2 * Math.atan2(Math.sqrt(a), Math.sqrt(1 - a));
    return R * c;
}

function toRadians(degrees) {
    return degrees * (Math.PI / 180);
}

function showSOSInDeviceItem(deviceId, alert, responder) {
    const deviceRow = document.querySelector(`[data-device-id="${deviceId}"]`);
    if (!deviceRow) {
        console.warn(`[SOS] Device row not found for ${deviceId}`);
        return;
    }
    
    deviceRow.classList.add('sos-active');
    
    const oldBanner = deviceRow.querySelector('.sos-device-banner');
    if (oldBanner) oldBanner.remove();
    
    const oldResponder = deviceRow.querySelector('.nearest-responder');
    if (oldResponder) oldResponder.remove();
    
    // SOS Banner with state + hotline tracker
    const banner = document.createElement('div');
    banner.className = 'sos-device-banner';

    const eState = alert.emergency_state || 'SOS_TRIGGERED';
    const stateLabels = {
        'SOS_TRIGGERED': 'SOS Triggered',
        'HOTLINE_PENDING': 'Waiting for Hotline',
        'RESPONDING': 'Responder En Route',
        'RESOLVED': 'Resolved',
        'FALSE_ALARM': 'False Alarm'
    };
    const stateColors = {
        'SOS_TRIGGERED': '#e82222',
        'HOTLINE_PENDING': '#d29922',
        'RESPONDING': '#3fb950',
        'RESOLVED': '#3fb950',
        'FALSE_ALARM': '#8b949e'
    };
    const stateColor = stateColors[eState] || '#e82222';
    const stateLabel = stateLabels[eState] || eState;

    // Build hotline tracker HTML
    let hotlineTrackerHTML = '';
    const declined = alert.declined_responders || [];
    const notifiedName = alert.notified_hotline_name || '';
    const respondingName = alert.responder_name || '';
    const commMode = alert.comm_mode || '';

    if (declined.length > 0 || notifiedName || respondingName) {
        let items = '';
        declined.forEach(function(r) {
            items += `<div style="display:flex;align-items:center;gap:6px;padding:4px 8px;border-radius:4px;background:rgba(232,34,34,.08);margin-bottom:2px;font-size:12px;">
                <span style="color:#e82222;">✗</span>
                <span style="flex:1;font-weight:600;">${_escDash(r.name || 'Unknown')}</span>
                <span style="font-size:10px;font-weight:700;color:#e82222;background:rgba(232,34,34,.15);padding:1px 6px;border-radius:3px;">DECLINED</span>
            </div>`;
        });
        if (notifiedName && !respondingName) {
            items += `<div style="display:flex;align-items:center;gap:6px;padding:4px 8px;border-radius:4px;background:rgba(210,153,34,.08);margin-bottom:2px;font-size:12px;">
                <span style="color:#d29922;">⏳</span>
                <span style="flex:1;font-weight:600;">${_escDash(notifiedName)}</span>
                <span style="font-size:10px;font-weight:700;color:#d29922;background:rgba(210,153,34,.15);padding:1px 6px;border-radius:3px;">NOTIFIED</span>
            </div>`;
        }
        if (respondingName) {
            items += `<div style="display:flex;align-items:center;gap:6px;padding:4px 8px;border-radius:4px;background:rgba(63,185,80,.08);margin-bottom:2px;font-size:12px;">
                <span style="color:#3fb950;">✓</span>
                <span style="flex:1;font-weight:600;">${_escDash(respondingName)}</span>
                <span style="font-size:10px;font-weight:700;color:#3fb950;background:rgba(63,185,80,.15);padding:1px 6px;border-radius:3px;">RESPONDING</span>
            </div>`;
        }
        hotlineTrackerHTML = `
            <div style="margin-top:8px;padding:8px 10px;background:#161b22;border:1px solid #30363d;border-radius:8px;">
                <div style="font-size:11px;font-weight:700;color:#8b949e;text-transform:uppercase;letter-spacing:.5px;margin-bottom:4px;">Hotline Status</div>
                ${items}
            </div>`;
    }

    banner.innerHTML = `
        <div style="display:flex;align-items:center;gap:8px;">
            <span class="sos-icon">🚨</span>
            <span>EMERGENCY SOS ACTIVE</span>
            <span style="margin-left:auto;font-size:11px;font-weight:700;padding:3px 10px;border-radius:12px;background:${stateColor}22;color:${stateColor};border:1px solid ${stateColor};">${stateLabel}</span>
            ${commMode ? `<span style="font-size:10px;font-weight:600;padding:2px 8px;border-radius:10px;background:#21262d;color:#8b949e;border:1px solid #30363d;">${commMode === 'GSM_FALLBACK' ? 'GSM' : 'LoRa'}</span>` : ''}
        </div>
        ${hotlineTrackerHTML}
    `;
    
    const header = deviceRow.querySelector('.device-row-main');
    if (header) {
        header.after(banner);
    }
    
    // Get top 3 nearest responders
    const allHotlines = allNearbyHotlines[alert._id] || [];
    const topResponders = allHotlines.slice(0, 3);
    
    console.log(`[SOS] Showing top ${topResponders.length} responders for ${deviceId}`);
    
    const responderSection = document.createElement('div');
    responderSection.className = 'nearest-responder';
    
    // ✅ HANDLE CASE: No hotlines available
    if (topResponders.length === 0) {
        responderSection.innerHTML = `
            <div class="nearest-responder-header">⚠️ No Emergency Responders Found</div>
            <div class="responder-warning" style="padding: 16px; background: #FFF3CD; border-radius: 8px; color: #856404; margin-top: 12px;">
                <strong>⚠️ No hotlines configured</strong><br>
                Please add emergency hotlines in <strong>Settings > Hotlines</strong> to receive emergency assistance.
            </div>
            <div class="sos-actions" style="margin-top: 12px;">
                <button class="sos-btn sos-btn-hotlines" onclick="window.location.href='/hotlines'">
                    ➕ Add Hotlines
                </button>
                <button class="sos-btn sos-btn-map" data-alert-id="${alert._id}">
                    🗺️ View on Map
                </button>
                <button class="sos-btn sos-btn-false-alarm" data-alert-id="${alert._id}" data-device-id="${deviceId}">
                    ⚠️ False Alarm
                </button>
            </div>
        `;
        
        deviceRow.appendChild(responderSection);
        
        // Attach map and false alarm buttons
        const mapBtn = responderSection.querySelector('.sos-btn-map');
        if (mapBtn) {
            mapBtn.addEventListener('click', () => {
                const alertId = mapBtn.getAttribute('data-alert-id');
                viewSOSAlert(alertId);
            });
        }
        
        const falseAlarmBtn = responderSection.querySelector('.sos-btn-false-alarm');
        if (falseAlarmBtn) {
            falseAlarmBtn.addEventListener('click', () => {
                const alertId = falseAlarmBtn.getAttribute('data-alert-id');
                const deviceId = falseAlarmBtn.getAttribute('data-device-id');
                markFalseAlarm(alertId, deviceId);
            });
        }
        
        console.log(`[SOS] ⚠️  No responders available - showing warning UI`);
        return;
    }
    
    // ✅ NORMAL CASE: Show responder cards with "Show on Map" buttons
    const responderCards = topResponders.map((hotline, index) => {
        const distanceText = hotline.distance < 1 
            ? `${hotline.distance_meters}m away`
            : `${hotline.distance.toFixed(2)}km away`;
        
        const rankEmoji = index === 0 ? '🥇' : index === 1 ? '🥈' : '🥉';
        const phone = hotline.phone || hotline.hotline || 'N/A';
        
        return `
            <div class="responder-card ${index === 0 ? 'nearest' : ''}" data-responder-index="${index}">
                <div class="responder-rank">${rankEmoji}</div>
                <div class="responder-content">
                    <div class="responder-name">${hotline.name}</div>
                    <div class="responder-details">
                        ${hotline.category ? `<span class="hotline-category">${hotline.category}</span>` : ''}
                        ${hotline.location || 'N/A'}<br>
                        📞 ${phone}
                    </div>
                    <div class="responder-distance">📏 ${distanceText}</div>
                    <button class="sos-btn-show-map" 
                            data-hotline-lat="${hotline.lat}"
                            data-hotline-lng="${hotline.lng}"
                            data-hotline-name="${hotline.name}"
                            title="Show this responder on map">
                        🗺️ Show on Map
                    </button>
                </div>
                <button class="sos-btn-send" 
                        data-device-id="${deviceId}" 
                        data-alert-id="${alert._id}" 
                        data-responder-index="${index}"
                        data-responder-name="${hotline.name}"
                        data-responder-phone="${phone}">
                    <span class="btn-icon">📱</span>
                    <span class="btn-text">Send SMS</span>
                </button>
            </div>
        `;
    }).join('');
    
    responderSection.innerHTML = `
        <div class="nearest-responder-header">
            🚨 ${topResponders.length} Nearest Emergency Responders
        </div>
        <div class="responder-cards-container">
            ${responderCards}
        </div>
        <div class="sos-actions" style="margin-top: 12px;">
            <button class="sos-btn sos-btn-map-all" data-alert-id="${alert._id}">
                🗺️ View All on Map (${allHotlines.length})
            </button>
            <button class="sos-btn sos-btn-false-alarm" data-alert-id="${alert._id}" data-device-id="${deviceId}">
                ⚠️ False Alarm
            </button>
        </div>
    `;
    
    deviceRow.appendChild(responderSection);
    
    // ✅ Attach "Show on Map" button for each card
    responderSection.querySelectorAll('.sos-btn-show-map').forEach(btn => {
        btn.addEventListener('click', (e) => {
            e.stopPropagation();
            const lat = parseFloat(btn.getAttribute('data-hotline-lat'));
            const lng = parseFloat(btn.getAttribute('data-hotline-lng'));
            const name = btn.getAttribute('data-hotline-name');
            
            if (!isNaN(lat) && !isNaN(lng)) {
                // Center map on this hotline
                map.setView([lat, lng], 16);
                
                // Find and highlight this hotline marker
                const hotline = topResponders.find(h => h.name === name);
                if (hotline) {
                    highlightHotlineOnMap(hotline);
                    showToast(`📍 Showing ${name} on map`, 'info');
                }
            }
        });
    });
    
    // Attach event listeners for SMS buttons
    responderSection.querySelectorAll('.sos-btn-send').forEach(btn => {
        btn.addEventListener('click', async (e) => {
            e.stopPropagation();
            
            const deviceId = btn.getAttribute('data-device-id');
            const alertId = btn.getAttribute('data-alert-id');
            const responderIndex = parseInt(btn.getAttribute('data-responder-index'));
            const responderName = btn.getAttribute('data-responder-name');
            const responderPhone = btn.getAttribute('data-responder-phone');
            
            await sendSMSToResponder(btn, deviceId, alertId, responderIndex, responderName, responderPhone);
        });
    });
    
    // "View All on Map" button
    const mapAllBtn = responderSection.querySelector('.sos-btn-map-all');
    if (mapAllBtn) {
        mapAllBtn.addEventListener('click', () => {
            const alertId = mapAllBtn.getAttribute('data-alert-id');
            viewSOSAlert(alertId);
        });
    }
    
    // False alarm button
    const falseAlarmBtn = responderSection.querySelector('.sos-btn-false-alarm');
    if (falseAlarmBtn) {
        falseAlarmBtn.addEventListener('click', () => {
            const alertId = falseAlarmBtn.getAttribute('data-alert-id');
            const deviceId = falseAlarmBtn.getAttribute('data-device-id');
            markFalseAlarm(alertId, deviceId);
        });
    }
    
    // ✅ AUTO-PLOT hotlines when SOS appears (so they're already visible)
    if (allHotlines.length > 0) {
        plotHotlinesOnMap(allHotlines, alert._id);
    }
    
    console.log(`[SOS] ✓ SOS UI attached for ${deviceId} with ${topResponders.length} responders`);
}

// Refresh SOS banner in-place when state/hotline data changes
function _refreshSOSBanner(deviceRow, alert) {
    const eState = alert.emergency_state || 'SOS_TRIGGERED';
    const stateLabels = {
        'SOS_TRIGGERED': 'SOS Triggered',
        'HOTLINE_PENDING': 'Waiting for Hotline',
        'RESPONDING': 'Responder En Route',
        'RESOLVED': 'Resolved',
        'FALSE_ALARM': 'False Alarm'
    };
    const stateColors = {
        'SOS_TRIGGERED': '#e82222',
        'HOTLINE_PENDING': '#d29922',
        'RESPONDING': '#3fb950',
        'RESOLVED': '#3fb950',
        'FALSE_ALARM': '#8b949e'
    };
    const stateColor = stateColors[eState] || '#e82222';
    const stateLabel = stateLabels[eState] || eState;
    const declined = alert.declined_responders || [];
    const notifiedName = alert.notified_hotline_name || '';
    const respondingName = alert.responder_name || '';
    const commMode = alert.comm_mode || '';

    let hotlineTrackerHTML = '';
    if (declined.length > 0 || notifiedName || respondingName) {
        let items = '';
        declined.forEach(function(r) {
            items += `<div style="display:flex;align-items:center;gap:6px;padding:4px 8px;border-radius:4px;background:rgba(232,34,34,.08);margin-bottom:2px;font-size:12px;">
                <span style="color:#e82222;">✗</span>
                <span style="flex:1;font-weight:600;">${_escDash(r.name || 'Unknown')}</span>
                <span style="font-size:10px;font-weight:700;color:#e82222;background:rgba(232,34,34,.15);padding:1px 6px;border-radius:3px;">DECLINED</span>
            </div>`;
        });
        if (notifiedName && !respondingName) {
            items += `<div style="display:flex;align-items:center;gap:6px;padding:4px 8px;border-radius:4px;background:rgba(210,153,34,.08);margin-bottom:2px;font-size:12px;">
                <span style="color:#d29922;">⏳</span>
                <span style="flex:1;font-weight:600;">${_escDash(notifiedName)}</span>
                <span style="font-size:10px;font-weight:700;color:#d29922;background:rgba(210,153,34,.15);padding:1px 6px;border-radius:3px;">NOTIFIED</span>
            </div>`;
        }
        if (respondingName) {
            items += `<div style="display:flex;align-items:center;gap:6px;padding:4px 8px;border-radius:4px;background:rgba(63,185,80,.08);margin-bottom:2px;font-size:12px;">
                <span style="color:#3fb950;">✓</span>
                <span style="flex:1;font-weight:600;">${_escDash(respondingName)}</span>
                <span style="font-size:10px;font-weight:700;color:#3fb950;background:rgba(63,185,80,.15);padding:1px 6px;border-radius:3px;">RESPONDING</span>
            </div>`;
        }
        hotlineTrackerHTML = `
            <div style="margin-top:8px;padding:8px 10px;background:#161b22;border:1px solid #30363d;border-radius:8px;">
                <div style="font-size:11px;font-weight:700;color:#8b949e;text-transform:uppercase;letter-spacing:.5px;margin-bottom:4px;">Hotline Status</div>
                ${items}
            </div>`;
    }

    const banner = document.createElement('div');
    banner.className = 'sos-device-banner';
    banner.innerHTML = `
        <div style="display:flex;align-items:center;gap:8px;">
            <span class="sos-icon">🚨</span>
            <span>EMERGENCY SOS ACTIVE</span>
            <span style="margin-left:auto;font-size:11px;font-weight:700;padding:3px 10px;border-radius:12px;background:${stateColor}22;color:${stateColor};border:1px solid ${stateColor};">${stateLabel}</span>
            ${commMode ? `<span style="font-size:10px;font-weight:600;padding:2px 8px;border-radius:10px;background:#21262d;color:#8b949e;border:1px solid #30363d;">${commMode === 'GSM_FALLBACK' ? 'GSM' : 'LoRa'}</span>` : ''}
        </div>
        ${hotlineTrackerHTML}
    `;
    const header = deviceRow.querySelector('.device-row-main');
    if (header) {
        header.after(banner);
    }
}

// Escape HTML for dashboard hotline tracker
function _escDash(s) {
    var d = document.createElement('div');
    d.textContent = s;
    return d.innerHTML;
}

// ADD CSS for the new "Show on Map" button in cards:
const style = document.createElement('style');
style.textContent = `
    .sos-btn-show-map {
        background: #2196F3;
        color: white;
        border: none;
        border-radius: 4px;
        padding: 6px 12px;
        font-size: 14px;
        cursor: pointer;
        transition: background 0.3s;
        display: inline-flex;
        align-items: center;
        gap: 4px;
    }
    
    .sos-btn-show-map:hover {
        background: #1976D2;
    }
    
    .sos-btn-show-map:focus {
        outline: none;
        box-shadow: 0 0 0 3px rgba(33, 150, 243, 0.5);
    }
    
    .sos-btn-show-map .btn-icon {
        font-size: 16px;
    }
`;
document.head.appendChild(style);

// ============================================
// DEVICE LIST ACCORDION (legacy — graceful no-op if elements missing)
// ============================================
(function deviceAccordionLogic() {
    const header = document.getElementById('deviceSectionHeader');
    const content = document.getElementById('deviceSectionContent');
    const toggleBtn = document.getElementById('deviceAccordionToggle');
    
    if (header && content && toggleBtn) {
        const savedState = localStorage.getItem('deviceListExpanded');
        const isExpanded = savedState === null ? true : savedState === 'true';
        
        if (!isExpanded) {
            header.classList.add('collapsed');
            content.classList.add('collapsed');
        }
        
        function toggleDeviceList() {
            const isCurrentlyCollapsed = header.classList.contains('collapsed');
            if (isCurrentlyCollapsed) {
                header.classList.remove('collapsed');
                content.classList.remove('collapsed');
                localStorage.setItem('deviceListExpanded', 'true');
            } else {
                header.classList.add('collapsed');
                content.classList.add('collapsed');
                localStorage.setItem('deviceListExpanded', 'false');
            }
        }
        
        header.addEventListener('click', toggleDeviceList);
        toggleBtn.addEventListener('click', (e) => {
            e.stopPropagation();
            toggleDeviceList();
        });
    }
    
    // Update device count — always define this global function
    const deviceCountEl = document.getElementById('deviceCount');
    window.updateDeviceCount = function(count) {
        if (deviceCountEl) {
            deviceCountEl.textContent = count || '0';
        }
    };
})();