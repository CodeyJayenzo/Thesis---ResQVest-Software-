let map;
let victimMarkers = {}; // ✅ Support multiple victims
let responderMarker;
let routeLines = {}; // ✅ Multiple route lines
let isTracking = true;
let alertsData = {}; // ✅ Store multiple alerts
let responderLocation = null;
let alertStartTimes = {}; // ✅ Track start time for each alert
let activeAlerts = []; // ✅ List of active alert IDs
let currentStatus = 'pending'; // Track rescue status
let locationUpdateInterval = null;

// Initialize map and start monitoring
document.addEventListener('DOMContentLoaded', () => {
    initMap();
    loadAllActiveAlerts(); // ✅ Load all active SOS alerts
    startLocationTracking();
    startAutoRefresh();
});

// Initialize Leaflet map
function initMap() {
    map = L.map('emergencyMap').setView([13.7565, 121.0583], 13); // Default to Batangas

    L.tileLayer('https://{s}.tile.openstreetmap.org/{z}/{x}/{y}.png', {
        attribution: '© OpenStreetMap contributors',
        maxZoom: 19
    }).addTo(map);

    // Add custom CSS for markers
    const style = document.createElement('style');
    style.innerHTML = `
        .victim-marker, .responder-marker {
            position: relative;
        }
        .marker-pulse {
            position: absolute;
            width: 40px;
            height: 40px;
            border-radius: 50%;
            background: rgba(220, 53, 69, 0.4);
            animation: pulse-ring 2s infinite;
        }
        @keyframes pulse-ring {
            0% { transform: scale(1); opacity: 1; }
            100% { transform: scale(2); opacity: 0; }
        }
        .marker-icon {
            position: relative;
            z-index: 10;
            font-size: 30px;
            text-align: center;
            line-height: 40px;
        }
        .responder-marker .marker-icon {
            font-size: 35px;
            filter: drop-shadow(0 0 5px rgba(0,123,255,0.8));
        }
        .alert-list {
            max-height: 400px;
            overflow-y: auto;
            margin-top: 10px;
        }
        .alert-item {
            padding: 15px;
            margin-bottom: 10px;
            background: rgba(255, 255, 255, 0.1);
            border-radius: 8px;
            cursor: pointer;
            transition: background 0.3s;
            border-left: 4px solid #dc3545;
        }
        .alert-item:hover {
            background: rgba(255, 255, 255, 0.2);
        }
        .alert-item.selected {
            background: rgba(220, 53, 69, 0.3);
            border-left-color: #ffc107;
        }
        .alert-item-header {
            display: flex;
            justify-content: space-between;
            margin-bottom: 8px;
        }
        .alert-device {
            font-weight: bold;
            font-size: 16px;
        }
        .alert-distance {
            color: #ffc107;
            font-weight: bold;
        }
        .alert-details {
            font-size: 14px;
            opacity: 0.9;
        }
        .gps-accuracy {
            position: absolute;
            bottom: 80px;
            right: 10px;
            background: rgba(0, 0, 0, 0.7);
            color: white;
            padding: 10px;
            border-radius: 8px;
            font-size: 12px;
        }
        .gps-accuracy.good { border-left: 4px solid #28a745; }
        .gps-accuracy.fair { border-left: 4px solid #ffc107; }
        .gps-accuracy.poor { border-left: 4px solid #dc3545; }
    `;
    document.head.appendChild(style);
}

// ✅ Load ALL active SOS alerts from server
async function loadAllActiveAlerts() {
    try {
        // If specific alert ID provided (from SMS link), load that first
        if (typeof ALERT_ID !== 'undefined' && ALERT_ID) {
            await loadSingleAlert(ALERT_ID);
        }

        // Then load all other active alerts
        const response = await fetch('/api/sos?status=active');
        const data = await response.json();

        if (!data.success) {
            console.error('Failed to load alerts');
            return;
        }

        // Filter only unresolved alerts
        activeAlerts = data.alerts.filter(alert => !alert.resolved);

        console.log(`✓ Loaded ${activeAlerts.length} active SOS alerts`);

        // Display all alerts
        activeAlerts.forEach(alert => {
            alertsData[alert._id] = alert;
            alertStartTimes[alert._id] = new Date(alert.timestamp);
            updateVictimMarker(alert);
        });

        displayAlertsList();

        // If no specific alert, select the nearest one
        if ((!ALERT_ID || ALERT_ID === '') && activeAlerts.length > 0 && responderLocation) {
            selectNearestAlert();
        }

    } catch (error) {
        console.error('Error loading alerts:', error);
        showError('Failed to load active alerts');
    }
}

// ✅ Load single alert (from SMS link)
async function loadSingleAlert(alertId) {
    try {
        const response = await fetch(`/api/sos/alert/${alertId}`);
        const data = await response.json();

        if (data.success && !data.alert.resolved) {
            alertsData[alertId] = data.alert;
            alertStartTimes[alertId] = new Date(data.alert.timestamp);
            updateVictimMarker(data.alert);
            selectAlert(alertId);
        }
    } catch (error) {
        console.error('Error loading single alert:', error);
    }
}

// ✅ Display list of all active alerts in sidebar
function displayAlertsList() {
    const alertList = document.querySelector('.alert-list') || createAlertListElement();
    alertList.innerHTML = '';

    if (activeAlerts.length === 0) {
        alertList.innerHTML = '<p class="no-data">No active SOS alerts</p>';
        return;
    }

    // Sort by distance (if responder location available)
    const sortedAlerts = activeAlerts.sort((a, b) => {
        if (!responderLocation) return 0;
        
        const distA = calculateDistance(
            a.latitude, a.longitude,
            responderLocation.lat, responderLocation.lng
        );
        const distB = calculateDistance(
            b.latitude, b.longitude,
            responderLocation.lat, responderLocation.lng
        );
        
        return distA - distB;
    });

    sortedAlerts.forEach(alert => {
        const alertItem = document.createElement('div');
        alertItem.className = 'alert-item';
        alertItem.id = `alert-item-${alert._id}`;
        alertItem.onclick = () => selectAlert(alert._id);

        let distance = 'Calculating...';
        if (responderLocation) {
            const dist = calculateDistance(
                alert.latitude, alert.longitude,
                responderLocation.lat, responderLocation.lng
            );
            distance = dist < 1 ? `${(dist * 1000).toFixed(0)}m` : `${dist.toFixed(2)}km`;
        }

        const duration = alertStartTimes[alert._id] 
            ? Math.floor((new Date() - alertStartTimes[alert._id]) / 1000 / 60)
            : 0;

        alertItem.innerHTML = `
            <div class="alert-item-header">
                <span class="alert-device">🚨 ${alert.device_id}</span>
                <span class="alert-distance">${distance}</span>
            </div>
            <div class="alert-details">
                <div>📍 ${alert.latitude.toFixed(4)}, ${alert.longitude.toFixed(4)}</div>
                <div>🔋 ${alert.battery || 'N/A'}% | ⏱️ ${duration}min ago</div>
                <div>📞 ${alert.phone || 'N/A'}</div>
            </div>
        `;

        alertList.appendChild(alertItem);
    });
}

// ✅ Create alert list element if it doesn't exist
function createAlertListElement() {
    const alertPanel = document.querySelector('.alert-panel');
    
    const section = document.createElement('div');
    section.className = 'alert-list-section';
    section.innerHTML = `
        <h3>Active SOS Alerts (${activeAlerts.length})</h3>
        <div class="alert-list"></div>
    `;
    
    // Insert at the top of alert panel
    alertPanel.insertBefore(section, alertPanel.firstChild);
    
    return section.querySelector('.alert-list');
}

// ✅ Select an alert (highlight and show details)
function selectAlert(alertId) {
    // Remove previous selection
    document.querySelectorAll('.alert-item').forEach(item => {
        item.classList.remove('selected');
    });

    // Add selection to clicked item
    const selectedItem = document.getElementById(`alert-item-${alertId}`);
    if (selectedItem) {
        selectedItem.classList.add('selected');
    }

    const alert = alertsData[alertId];
    if (!alert) return;

    // Update main alert card with selected alert
    displayAlertInfo(alert, alertId);

    // Center map on selected victim
    if (victimMarkers[alertId]) {
        map.setView(victimMarkers[alertId].getLatLng(), 15);
    }

    // Update route to selected victim
    if (responderLocation) {
        updateRoute(alertId);
    }
}

// ✅ Select nearest alert automatically
function selectNearestAlert() {
    if (!responderLocation || activeAlerts.length === 0) return;

    let nearest = null;
    let minDist = Infinity;

    activeAlerts.forEach(alert => {
        const dist = calculateDistance(
            alert.latitude, alert.longitude,
            responderLocation.lat, responderLocation.lng
        );

        if (dist < minDist) {
            minDist = dist;
            nearest = alert;
        }
    });

    if (nearest) {
        selectAlert(nearest._id);
    }
}

// Display alert information in main card
function displayAlertInfo(alert, alertId) {
    document.getElementById('deviceId').textContent = alert.device_id;
    document.getElementById('alertTime').textContent = formatDateTime(alert.timestamp);
    document.getElementById('battery').textContent = alert.battery ? `${alert.battery}%` : 'Unknown';
    document.getElementById('phone').textContent = alert.phone || 'Not available';
    
    if (alert.latitude && alert.longitude) {
        document.getElementById('coordinates').textContent = 
            `${alert.latitude.toFixed(6)}, ${alert.longitude.toFixed(6)}`;
        reverseGeocode(alert.latitude, alert.longitude);
    }

    // Update vitals
    document.getElementById('gpsFix').textContent = alert.gps_status || 'Unknown';
    document.getElementById('heading').textContent = alert.heading ? `${alert.heading}°` : '-';
    document.getElementById('orientation').textContent = alert.orientation || '-';
    document.getElementById('signalStrength').textContent = 
        alert.signal ? `${alert.signal} CSQ` : 'Unknown';

    // Update duration
    updateDuration(alertId);

    // Store current selected alert ID
    window.currentSelectedAlert = alertId;
}

// ✅ Update or create victim marker on map
function updateVictimMarker(alert) {
    if (!alert.latitude || !alert.longitude) return;

    const victimPos = [alert.latitude, alert.longitude];
    const alertId = alert._id;

    if (victimMarkers[alertId]) {
        // Update existing marker
        victimMarkers[alertId].setLatLng(victimPos);
    } else {
        // Create new marker
        const victimIcon = L.divIcon({
            className: 'victim-marker',
            html: `<div class="marker-pulse"></div><div class="marker-icon">🚨</div>`,
            iconSize: [40, 40]
        });
        
        victimMarkers[alertId] = L.marker(victimPos, { icon: victimIcon })
            .addTo(map)
            .bindPopup(`
                <b>🚨 EMERGENCY</b><br>
                Device: ${alert.device_id}<br>
                Battery: ${alert.battery || 'N/A'}%<br>
                Phone: ${alert.phone || 'N/A'}<br>
                Time: ${formatTime(alert.timestamp)}<br>
                <button onclick="selectAlert('${alertId}')" style="margin-top:5px;padding:5px 10px;background:#dc3545;color:white;border:none;border-radius:4px;cursor:pointer;">
                    View Details
                </button>
            `);
    }

    // If this is the first/only alert, center on it
    if (Object.keys(victimMarkers).length === 1) {
        map.setView(victimPos, 15);
    }
}


// ✅ Add status buttons to UI (add to HTML first)
function addStatusButtons() {
    const actionsDiv = document.querySelector('.emergency-actions');
    if (!actionsDiv) return;
    
    // Replace existing buttons with status flow
    actionsDiv.innerHTML = `
        <button id="respondingBtn" class="action-btn btn-responding" onclick="updateStatus('responding')">
            <span class="btn-icon">🚗</span>
            <span class="btn-text">I'm Responding</span>
        </button>
        
        <button id="arrivedBtn" class="action-btn btn-arrived" onclick="updateStatus('arrived')" disabled>
            <span class="btn-icon">📍</span>
            <span class="btn-text">I've Arrived</span>
        </button>
        
        <button id="rescuedBtn" class="action-btn btn-rescued" onclick="updateStatus('rescued')" disabled>
            <span class="btn-icon">✅</span>
            <span class="btn-text">Victim Rescued</span>
        </button>
        
        <button class="action-btn btn-cancel" onclick="markFalseAlarm()">
            <span class="btn-icon">⚠️</span>
            <span class="btn-text">False Alarm</span>
        </button>
    `;
}

// ✅ Update rescue status
async function updateStatus(newStatus) {
    if (currentStatus === 'rescued') {
        showError('This rescue has already been completed');
        return;
    }
    
    const statusMap = {
        'responding': 'en route to victim',
        'arrived': 'arrived at location',
        'rescued': 'rescued the victim'
    };
    
    const confirmMsg = `Confirm: You have ${statusMap[newStatus]}?`;
    if (!confirm(confirmMsg)) return;
    
    try {
        const response = await fetch(`/api/sos/${ALERT_ID}/status`, {
            method: 'POST',
            headers: { 'Content-Type': 'application/json' },
            body: JSON.stringify({
                status: newStatus,
                responder_id: RESPONDER_ID,
                responder_name: AGENCY || 'Emergency Responder',
                responder_location: responderLocation
            })
        });
        
        const data = await response.json();
        
        if (data.success) {
            currentStatus = newStatus;
            updateButtonStates();
            showSuccess(`Status updated: ${statusMap[newStatus]}`);
            
            // If responding, start location tracking
            if (newStatus === 'responding') {
                startLocationBroadcast();
            }
            
            // If rescued, show completion modal
            if (newStatus === 'rescued') {
                stopLocationBroadcast();
                showRescueComplete();
            }
        } else {
            showError(data.error || 'Failed to update status');
        }
    } catch (error) {
        console.error('Status update error:', error);
        showError('Network error occurred');
    }
}

// ✅ Update button states based on current status
function updateButtonStates() {
    const respondingBtn = document.getElementById('respondingBtn');
    const arrivedBtn = document.getElementById('arrivedBtn');
    const rescuedBtn = document.getElementById('rescuedBtn');
    
    if (!respondingBtn) return;
    
    switch (currentStatus) {
        case 'pending':
            respondingBtn.disabled = false;
            arrivedBtn.disabled = true;
            rescuedBtn.disabled = true;
            break;
        case 'responding':
            respondingBtn.disabled = true;
            respondingBtn.classList.add('btn-active');
            arrivedBtn.disabled = false;
            rescuedBtn.disabled = true;
            break;
        case 'arrived':
            respondingBtn.disabled = true;
            arrivedBtn.disabled = true;
            arrivedBtn.classList.add('btn-active');
            rescuedBtn.disabled = false;
            break;
        case 'rescued':
            respondingBtn.disabled = true;
            arrivedBtn.disabled = true;
            rescuedBtn.disabled = true;
            rescuedBtn.classList.add('btn-active');
            break;
    }
}

// ✅ Start broadcasting responder location (every 5 seconds)
function startLocationBroadcast() {
    if (locationUpdateInterval) return; // Already broadcasting
    
    console.log('[LOCATION] Starting location broadcast');
    
    locationUpdateInterval = setInterval(async () => {
        if (!responderLocation) return;
        
        try {
            await fetch(`/api/sos/${ALERT_ID}/responder-location`, {
                method: 'POST',
                headers: { 'Content-Type': 'application/json' },
                body: JSON.stringify({ location: responderLocation })
            });
            
            console.log('[LOCATION] Broadcasted:', responderLocation);
        } catch (error) {
            console.error('[LOCATION] Broadcast failed:', error);
        }
    }, 5000); // Every 5 seconds
}

// ✅ Stop broadcasting location
function stopLocationBroadcast() {
    if (locationUpdateInterval) {
        clearInterval(locationUpdateInterval);
        locationUpdateInterval = null;
        console.log('[LOCATION] Stopped location broadcast');
    }
}

// ✅ Show rescue complete modal
function showRescueComplete() {
    document.getElementById('rescuedAlertId').textContent = ALERT_ID;
    document.getElementById('rescueModal').classList.remove('hidden');
    
    // Redirect to dashboard after 5 seconds
    setTimeout(() => {
        window.location.href = '/dashboard';
    }, 5000);
}

// ✅ Initialize status buttons on page load
document.addEventListener('DOMContentLoaded', () => {
    addStatusButtons();
    updateButtonStates();
    
    // Load initial status from server
    loadInitialStatus();
});

// ✅ Load initial status if responder already started
async function loadInitialStatus() {
    try {
        const response = await fetch(`/api/sos/alert/${ALERT_ID}`);
        const data = await response.json();
        
        if (data.success && data.alert.rescue_status) {
            currentStatus = data.alert.rescue_status;
            updateButtonStates();
            
            if (currentStatus === 'responding') {
                startLocationBroadcast();
            }
        }
    } catch (error) {
        console.error('Failed to load initial status:', error);
    }
}
// ✅ Start tracking responder's location with high accuracy
function startLocationTracking() {
    if (!('geolocation' in navigator)) {
        document.getElementById('responderLocation').textContent = 'GPS not supported';
        showError('Your device does not support GPS tracking');
        return;
    }

    // Request high-accuracy GPS permission
    navigator.geolocation.getCurrentPosition(
        (position) => {
            console.log('✓ GPS permission granted');
        },
        (error) => {
            console.error('GPS permission denied:', error);
            showError('Please enable GPS/Location access for this page');
        }
    );

    // ✅ Watch position with high accuracy settings
    const watchId = navigator.geolocation.watchPosition(
        (position) => {
            responderLocation = {
                lat: position.coords.latitude,
                lng: position.coords.longitude,
                accuracy: position.coords.accuracy,
                heading: position.coords.heading,
                speed: position.coords.speed
            };

            updateResponderMarker();
            updateAllDistances();
            displayGPSAccuracy(position.coords.accuracy);
            
            document.getElementById('responderLocation').textContent = 
                `${responderLocation.lat.toFixed(6)}, ${responderLocation.lng.toFixed(6)}`;

            console.log(`📍 Responder location updated: ${responderLocation.lat.toFixed(6)}, ${responderLocation.lng.toFixed(6)} (±${responderLocation.accuracy.toFixed(0)}m)`);
        },
        (error) => {
            console.error('Geolocation error:', error);
            
            let errorMsg = 'Location unavailable';
            switch(error.code) {
                case error.PERMISSION_DENIED:
                    errorMsg = 'GPS access denied. Please enable location in settings.';
                    break;
                case error.POSITION_UNAVAILABLE:
                    errorMsg = 'GPS position unavailable. Check GPS settings.';
                    break;
                case error.TIMEOUT:
                    errorMsg = 'GPS timeout. Retrying...';
                    break;
            }
            
            document.getElementById('responderLocation').textContent = errorMsg;
            showError(errorMsg);
        },
        {
            enableHighAccuracy: true,  // ✅ Use GPS (not WiFi/cellular triangulation)
            timeout: 10000,            // ✅ 10 second timeout
            maximumAge: 0              // ✅ No cached positions
        }
    );

    // Store watch ID to stop tracking later if needed
    window.gpsWatchId = watchId;
}

// ✅ Display GPS accuracy indicator
function displayGPSAccuracy(accuracy) {
    let accuracyDiv = document.querySelector('.gps-accuracy');
    
    if (!accuracyDiv) {
        accuracyDiv = document.createElement('div');
        accuracyDiv.className = 'gps-accuracy';
        document.querySelector('.map-container').appendChild(accuracyDiv);
    }

    let status = 'good';
    let icon = '🟢';
    
    if (accuracy > 50) {
        status = 'poor';
        icon = '🔴';
    } else if (accuracy > 20) {
        status = 'fair';
        icon = '🟡';
    }

    accuracyDiv.className = `gps-accuracy ${status}`;
    accuracyDiv.innerHTML = `
        ${icon} <strong>GPS Accuracy</strong><br>
        ±${accuracy.toFixed(0)} meters<br>
        <small>${status.toUpperCase()}</small>
    `;
}

// Update responder marker on map
function updateResponderMarker() {
    if (!responderLocation) return;

    const responderPos = [responderLocation.lat, responderLocation.lng];

    if (responderMarker) {
        responderMarker.setLatLng(responderPos);
    } else {
        const responderIcon = L.divIcon({
            className: 'responder-marker',
            html: '<div class="marker-icon">👤</div>',
            iconSize: [40, 40]
        });
        
        responderMarker = L.marker(responderPos, { icon: responderIcon })
            .addTo(map)
            .bindPopup(`<b>📍 Your Location</b><br>Responder: ${RESPONDER_ID}<br>Accuracy: ±${responderLocation.accuracy?.toFixed(0) || '?'}m`);
    }

    // ✅ Update popup with current accuracy
    if (responderMarker && responderLocation.accuracy) {
        responderMarker.getPopup().setContent(
            `<b>📍 Your Location</b><br>Responder: ${RESPONDER_ID}<br>Accuracy: ±${responderLocation.accuracy.toFixed(0)}m`
        );
    }

    if (isTracking && Object.keys(victimMarkers).length > 0) {
        // Fit map to show all victims and responder
        const bounds = L.latLngBounds([responderPos]);
        Object.values(victimMarkers).forEach(marker => {
            bounds.extend(marker.getLatLng());
        });
        map.fitBounds(bounds, { padding: [50, 50] });
    }

    // Update routes to all victims
    updateAllRoutes();

    // Auto-select nearest alert if none selected
    if (!window.currentSelectedAlert && activeAlerts.length > 0) {
        selectNearestAlert();
    }
}

// ✅ Calculate and display distances to all victims
function updateAllDistances() {
    if (!responderLocation) return;

    activeAlerts.forEach(alert => {
        const distance = calculateDistance(
            alert.latitude,
            alert.longitude,
            responderLocation.lat,
            responderLocation.lng
        );

        // Update distance in alert list
        const alertItem = document.getElementById(`alert-item-${alert._id}`);
        if (alertItem) {
            const distanceSpan = alertItem.querySelector('.alert-distance');
            if (distanceSpan) {
                distanceSpan.textContent = distance < 1 ? `${(distance * 1000).toFixed(0)}m` : `${distance.toFixed(2)}km`;
            }
        }
    });

    // Update main card distance if an alert is selected
    if (window.currentSelectedAlert) {
        const selectedAlert = alertsData[window.currentSelectedAlert];
        if (selectedAlert) {
            const distance = calculateDistance(
                selectedAlert.latitude,
                selectedAlert.longitude,
                responderLocation.lat,
                responderLocation.lng
            );
            document.getElementById('distance').textContent = 
                distance < 1 ? `${(distance * 1000).toFixed(0)} meters` : `${distance.toFixed(2)} km`;
        }
    }

    // Re-sort alert list by distance
    displayAlertsList();
}

// ✅ Draw route lines to all visible victims
function updateAllRoutes() {
    if (!responderMarker) return;

    const responderPos = responderMarker.getLatLng();

    // Clear old routes
    Object.values(routeLines).forEach(line => map.removeLayer(line));
    routeLines = {};

    // Draw routes to all victims (lighter for non-selected)
    Object.entries(victimMarkers).forEach(([alertId, marker]) => {
        const victimPos = marker.getLatLng();
        const isSelected = alertId === window.currentSelectedAlert;

        routeLines[alertId] = L.polyline([responderPos, victimPos], {
            color: isSelected ? '#ffc107' : '#6c757d',
            weight: isSelected ? 3 : 2,
            opacity: isSelected ? 0.9 : 0.4,
            dashArray: isSelected ? '10, 10' : '5, 10'
        }).addTo(map);
    });
}

// Draw route line to specific victim
function updateRoute(alertId) {
    if (!responderMarker || !victimMarkers[alertId]) return;

    const responderPos = responderMarker.getLatLng();
    const victimPos = victimMarkers[alertId].getLatLng();

    // Remove old route for this alert
    if (routeLines[alertId]) {
        map.removeLayer(routeLines[alertId]);
    }

    routeLines[alertId] = L.polyline([responderPos, victimPos], {
        color: '#ffc107',
        weight: 3,
        opacity: 0.9,
        dashArray: '10, 10'
    }).addTo(map);
}

// Calculate distance between two coordinates (Haversine formula)
function calculateDistance(lat1, lon1, lat2, lon2) {
    const R = 6371; // Earth's radius in km
    const dLat = (lat2 - lat1) * Math.PI / 180;
    const dLon = (lon2 - lon1) * Math.PI / 180;
    const a = 
        Math.sin(dLat / 2) * Math.sin(dLat / 2) +
        Math.cos(lat1 * Math.PI / 180) * Math.cos(lat2 * Math.PI / 180) *
        Math.sin(dLon / 2) * Math.sin(dLon / 2);
    const c = 2 * Math.atan2(Math.sqrt(a), Math.sqrt(1 - a));
    return R * c;
}

// Reverse geocode to get location name
async function reverseGeocode(lat, lng) {
    try {
        const response = await fetch(
            `https://nominatim.openstreetmap.org/reverse?format=json&lat=${lat}&lon=${lng}`
        );
        const data = await response.json();
        document.getElementById('location').textContent = 
            data.display_name || `${lat.toFixed(6)}, ${lng.toFixed(6)}`;
    } catch (error) {
        console.error('Reverse geocode error:', error);
        document.getElementById('location').textContent = `${lat.toFixed(6)}, ${lng.toFixed(6)}`;
    }
}

// ✅ Auto-refresh all active alerts every 5 seconds
function startAutoRefresh() {
    setInterval(async () => {
        try {
            const response = await fetch('/api/sos?status=active');
            const data = await response.json();
            
            if (data.success) {
                // Update existing alerts
                const currentActiveIds = data.alerts
                    .filter(a => !a.resolved)
                    .map(a => a._id);
                
                // Remove resolved alerts
                Object.keys(alertsData).forEach(id => {
                    if (!currentActiveIds.includes(id)) {
                        if (victimMarkers[id]) {
                            map.removeLayer(victimMarkers[id]);
                            delete victimMarkers[id];
                        }
                        if (routeLines[id]) {
                            map.removeLayer(routeLines[id]);
                            delete routeLines[id];
                        }
                        delete alertsData[id];
                        delete alertStartTimes[id];
                        
                        console.log(`✓ Alert ${id} resolved - removed from map`);
                    }
                });

                // Add new alerts or update existing
                data.alerts.filter(a => !a.resolved).forEach(alert => {
                    const isNew = !alertsData[alert._id];
                    
                    alertsData[alert._id] = alert;
                    
                    if (isNew) {
                        alertStartTimes[alert._id] = new Date(alert.timestamp);
                        console.log(`🚨 NEW SOS ALERT: ${alert.device_id}`);
                        
                        // Play sound notification for new alert
                        playAlertSound();
                    }
                    
                    updateVictimMarker(alert);
                });

                activeAlerts = data.alerts.filter(a => !a.resolved);
                displayAlertsList();

                // Update selected alert info
                if (window.currentSelectedAlert && alertsData[window.currentSelectedAlert]) {
                    displayAlertInfo(alertsData[window.currentSelectedAlert], window.currentSelectedAlert);
                }
            }
        } catch (error) {
            console.error('Auto-refresh error:', error);
        }
    }, 5000);
}

// ✅ Play sound notification for new SOS
function playAlertSound() {
    try {
        const audio = new Audio('data:audio/wav;base64,UklGRnoGAABXQVZFZm10IBAAAAABAAEAQB8AAEAfAAABAAgAZGF0YQoGAACBhYqFbF1fdJivrJBhNjVgodDbq2EcBj+a2/LDciUFLIHO8tiJNwgZaLvt559NEAxQp+PwtmMcBjiR1/LMeSwFJHfH8N2QQAoUXrTp66hVFApGn+DyvmwhBTGH0fPTgjMGHm7A7+OZRQ0XZrjv6qNWEgxDpObwvGYdBjGHy/HPZCU=');
        audio.play();
    } catch (error) {
        console.error('Could not play alert sound:', error);
    }
}

// Update duration display
function updateDuration(alertId) {
    if (alertStartTimes[alertId]) {
        const duration = Math.floor((new Date() - alertStartTimes[alertId]) / 1000);
        const hours = Math.floor(duration / 3600);
        const minutes = Math.floor((duration % 3600) / 60);
        const seconds = duration % 60;
        document.getElementById('duration').textContent = 
            `${String(hours).padStart(2, '0')}:${String(minutes).padStart(2, '0')}:${String(seconds).padStart(2, '0')}`;
    }
}

// Mark alert as rescued
async function markAsRescued() {
    const alertId = window.currentSelectedAlert;
    
    if (!alertId) {
        showError('No alert selected');
        return;
    }

    if (!confirm('Are you sure you want to mark this victim as rescued?')) return;

    try {
        const response = await fetch(`/api/sos/${alertId}/resolve`, {
            method: 'POST',
            headers: { 'Content-Type': 'application/json' },
            body: JSON.stringify({
                responder_id: RESPONDER_ID,
                responder_location: responderLocation
            })
        });

        const data = await response.json();

        if (data.success) {
            document.getElementById('rescuedAlertId').textContent = alertId;
            document.getElementById('rescueModal').classList.remove('hidden');
            
            // Remove from map
            if (victimMarkers[alertId]) {
                map.removeLayer(victimMarkers[alertId]);
                delete victimMarkers[alertId];
            }
            if (routeLines[alertId]) {
                map.removeLayer(routeLines[alertId]);
                delete routeLines[alertId];
            }

            delete alertsData[alertId];
            activeAlerts = activeAlerts.filter(a => a._id !== alertId);

            displayAlertsList();

            // Select next nearest alert if available
            if (activeAlerts.length > 0) {
                selectNearestAlert();
            } else {
                setTimeout(() => {
                    window.location.href = '/dashboard';
                }, 3000);
            }
        } else {
            showError(data.error || 'Failed to mark as rescued');
        }
    } catch (error) {
        console.error('Rescue error:', error);
        showError('Network error occurred');
    }
}

// Navigate to victim location
function startNavigation() {
    const alertId = window.currentSelectedAlert;
    
    if (!alertId || !alertsData[alertId]) {
        showError('No alert selected or location unavailable');
        return;
    }

    const alert = alertsData[alertId];

    // Open in default maps app
    const url = `https://www.google.com/maps/dir/?api=1&destination=${alert.latitude},${alert.longitude}`;
    window.open(url, '_blank');
}

// Call victim
function callVictim() {
    const alertId = window.currentSelectedAlert;
    
    if (!alertId || !alertsData[alertId] || !alertsData[alertId].phone) {
        showError('Phone number not available');
        return;
    }

    window.location.href = `tel:${alertsData[alertId].phone}`;
}

// Map controls
function centerOnAlert() {
    const alertId = window.currentSelectedAlert;
    if (alertId && victimMarkers[alertId]) {
        map.setView(victimMarkers[alertId].getLatLng(), 16);
    }
}

function centerOnResponder() {
    if (responderMarker) {
        map.setView(responderMarker.getLatLng(), 16);
    }
}

function toggleTracking() {
    isTracking = !isTracking;
    const btn = document.getElementById('trackingBtn');
    btn.style.background = isTracking ? '#dc3545' : '#6c757d';
    btn.title = isTracking ? 'Auto-tracking: ON' : 'Auto-tracking: OFF';
}

// Utility functions
function formatDateTime(timestamp) {
    const date = new Date(timestamp);
    return date.toLocaleString('en-US', {
        month: 'short',
        day: 'numeric',
        year: 'numeric',
        hour: '2-digit',
        minute: '2-digit'
    });
}

function formatTime(timestamp) {
    const date = new Date(timestamp);
    return date.toLocaleTimeString('en-US', {
        hour: '2-digit',
        minute: '2-digit'
    });
}

function showError(message) {
    document.getElementById('errorMessage').textContent = message;
    document.getElementById('errorModal').classList.remove('hidden');
}

function showSuccess(message) {
    alert(message);
}

function closeModal() {
    document.getElementById('rescueModal').classList.add('hidden');
}

function closeErrorModal() {
    document.getElementById('errorModal').classList.add('hidden');
}

// ✅ Cleanup on page unload
window.addEventListener('beforeunload', () => {
    if (window.gpsWatchId) {
        navigator.geolocation.clearWatch(window.gpsWatchId);
    }
});