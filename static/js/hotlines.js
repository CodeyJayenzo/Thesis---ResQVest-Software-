// ============================================
// GLOBALS
// ============================================
let map;
let markers = {};
let allHotlines = [];
let filteredHotlines = [];
let currentMode = 'all';
let activeLegendFilter = null;
let hiddenCategories = new Set(); // NEW: Track hidden categories

// ============================================
// INITIALIZE MAP (LEAFLET)
// ============================================
function initMap() {
    console.log('[HOTLINES] Initializing Leaflet map...');
    
    try {
        map = L.map('hl-map').setView([13.7565, 120.9842], 10);
        
        L.tileLayer('https://{s}.tile.openstreetmap.org/{z}/{x}/{y}.png', {
            attribution: '© OpenStreetMap contributors',
            maxZoom: 19
        }).addTo(map);
        
        console.log('[HOTLINES] ✓ Map initialized');
        loadHotlines();
    } catch (error) {
        console.error('[HOTLINES] ✗ Map error:', error);
    }
}

// ============================================
// LOAD HOTLINES FROM SERVER
// ============================================
async function loadHotlines() {
    console.log('[HOTLINES] Loading hotlines...');
    
    try {
        const response = await fetch('/api/hotlines');
        const result = await response.json();
        
        if (result.success) {
            allHotlines = result.hotlines || [];
            console.log(`[HOTLINES] ✓ Loaded ${allHotlines.length} hotlines`);
            
            // Auto-seed library if empty
            if (allHotlines.length === 0) {
                console.log('[HOTLINES] No hotlines found - auto-seeding library...');
                await autoSeedLibrary();
                return; // Will reload after seeding
            }
            
            updateLegendCounts();
            filterAndDisplay();
        } else {
            console.error('[HOTLINES] ✗ Load failed:', result.error);
            showError('Failed to load hotlines');
        }
    } catch (error) {
        console.error('[HOTLINES] ✗ Network error:', error);
        showError('Network error loading hotlines');
    }
}

// ============================================
// AUTO-SEED LIBRARY
// ============================================
async function autoSeedLibrary() {
    try {
        console.log('[HOTLINES] Auto-seeding library...');
        
        const response = await fetch('/api/hotlines/library/seed', {
            method: 'POST',
            headers: { 'Content-Type': 'application/json' }
        });
        
        const result = await response.json();
        
        if (result.success) {
            console.log(`[HOTLINES] ✓ Auto-seeded ${result.inserted} hotlines`);
            loadHotlines();
        } else {
            console.error('[HOTLINES] ✗ Auto-seed failed:', result.error);
            showError('Failed to load hotline library');
        }
    } catch (error) {
        console.error('[HOTLINES] ✗ Auto-seed error:', error);
        showError('Error loading hotline library');
    }
}

// ============================================
// UPDATE LEGEND COUNTS
// ============================================
function updateLegendCounts() {
    const categoryCounts = {};
    
    allHotlines.forEach(h => {
        const cat = h.category || 'library';
        categoryCounts[cat] = (categoryCounts[cat] || 0) + 1;
    });
    
    document.querySelectorAll('.legend span[data-cat]').forEach(badge => {
        const cat = badge.getAttribute('data-cat');
        const count = categoryCounts[cat] || 0;
        
        // Get original label (without count or visibility icon)
        const originalText = badge.getAttribute('data-original-label');
        if (!originalText) {
            badge.setAttribute('data-original-label', badge.textContent.trim());
        }
        const label = badge.getAttribute('data-original-label');
        
        // Check if category is hidden - USE TOGGLE ICON INSTEAD
        const isHidden = hiddenCategories.has(cat);
        const visibilityIcon = isHidden ? '⚪' : '🟢'; // OFF/ON indicator
        
        // Update badge text with count and visibility
        badge.innerHTML = count > 0 
            ? `<span class="visibility-icon">${visibilityIcon}</span> ${label} (${count})` 
            : `<span class="visibility-icon">${visibilityIcon}</span> ${label}`;
        
        // Style based on state
        if (count === 0) {
            badge.style.opacity = '0.3';
            badge.style.cursor = 'not-allowed';
            badge.classList.remove('hidden-category');
        } else {
            badge.style.opacity = isHidden ? '0.5' : '1';
            badge.style.cursor = 'pointer';
            if (isHidden) {
                badge.classList.add('hidden-category');
            } else {
                badge.classList.remove('hidden-category');
            }
        }
    });
}

// ============================================
// FILTER AND DISPLAY
// ============================================
function filterAndDisplay() {
    const searchTerm = document.getElementById('hl-search').value.toLowerCase();
    
    // Filter by mode
    filteredHotlines = allHotlines.filter(h => {
        if (currentMode === 'custom') {
            return h.category === 'custom';
        }
        return true;
    });
    
    // Filter by legend category
    if (activeLegendFilter) {
        filteredHotlines = filteredHotlines.filter(h => {
            return (h.category || 'library') === activeLegendFilter;
        });
    }
    
    // Filter by search
    if (searchTerm) {
        filteredHotlines = filteredHotlines.filter(h => {
            return (h.name && h.name.toLowerCase().includes(searchTerm)) ||
                   (h.location && h.location.toLowerCase().includes(searchTerm)) ||
                   (h.category && h.category.toLowerCase().includes(searchTerm)) ||
                   (h.hotline && h.hotline.toLowerCase().includes(searchTerm));
        });
    }
    
    console.log(`[HOTLINES] Filtered: ${filteredHotlines.length} hotlines`);
    
    displayList();
    displayMarkers();
}

// ============================================
// DISPLAY LIST
// ============================================
function displayList() {
    const list = document.getElementById('hl-list');
    
    if (filteredHotlines.length === 0) {
        list.innerHTML = '<div style="padding:16px;text-align:center;opacity:0.6;">No hotlines found</div>';
        return;
    }
    
    list.innerHTML = '';
    
    filteredHotlines.forEach(hotline => {
        const item = document.createElement('div');
        item.className = 'hl-item';
        item.setAttribute('data-id', hotline._id || hotline.id);
        
        const categoryColor = getCategoryColor(hotline.category);
        
        item.innerHTML = `
            <div class="hl-info">
                <div style="display:flex;justify-content:space-between;align-items:start;margin-bottom:8px;">
                    <strong style="color:#66bb6a;font-size:16px;">${hotline.name}</strong>
                    <span style="background:${categoryColor};color:#fff;padding:4px 8px;border-radius:4px;font-size:10px;font-weight:600;text-transform:uppercase;">${hotline.category || 'library'}</span>
                </div>
                <div style="font-size:13px;color:#a5d6a7;margin-bottom:6px;">
                    📍 ${hotline.location || 'Location not specified'}
                </div>
                <div style="font-size:15px;color:#66FF99;font-weight:700;margin-bottom:4px;">
                    📞 ${hotline.hotline || 'No number'}
                </div>
                ${hotline.city ? `<div style="font-size:12px;color:#81c784;margin-top:4px;">🏙️ ${hotline.city}</div>` : ''}
                ${hotline.coverage_radius ? `<div style="font-size:11px;color:#9dffb6;margin-top:2px;">📡 Coverage: ${(hotline.coverage_radius / 1000).toFixed(1)}km</div>` : ''}
            </div>
            <div class="hl-actions">
                <button class="view-hotline" data-id="${hotline._id || hotline.id}" title="View on map">📍 View</button>
                ${hotline.category === 'custom' ? `
                <button class="edit-hotline" data-id="${hotline._id}" title="Edit">✏️ Edit</button>
                <button class="delete-hotline" data-id="${hotline._id}" title="Delete">🗑️ Delete</button>` : ''}
            </div>
        `;
        
        list.appendChild(item);
    });
    
    attachListeners();
}

// ============================================
// DISPLAY MARKERS ON MAP (WITH VISIBILITY FILTER)
// ============================================
function displayMarkers() {
    // Clear existing markers
    Object.values(markers).forEach(marker => {
        map.removeLayer(marker);
    });
    markers = {};
    
    // Add new markers (excluding hidden categories)
    filteredHotlines.forEach(hotline => {
        const category = hotline.category || 'library';
        
        // Skip if category is hidden
        if (hiddenCategories.has(category)) {
            return;
        }
        
        if (hotline.lat && hotline.lng) {
            const lat = parseFloat(hotline.lat);
            const lng = parseFloat(hotline.lng);
            
            if (isNaN(lat) || isNaN(lng)) {
                console.warn(`[HOTLINES] Invalid coordinates for ${hotline.name}`);
                return;
            }
            
            const color = getCategoryColor(hotline.category);
            
            const icon = L.divIcon({
                html: `<div style="background:${color};width:28px;height:28px;border-radius:50%;border:3px solid white;box-shadow:0 2px 8px rgba(0,0,0,0.4);"></div>`,
                className: 'hotline-marker',
                iconSize: [28, 28],
                iconAnchor: [14, 14]
            });
            
            const marker = L.marker([lat, lng], { icon: icon }).addTo(map);
            
            marker.bindPopup(`
                <div style="padding:10px;min-width:220px;">
                    <h3 style="margin:0 0 10px 0;color:#2196F3;font-size:15px;">${hotline.name}</h3>
                    <div style="font-size:13px;line-height:1.8;">
                        <div><strong>📍 Location:</strong> ${hotline.location || 'N/A'}</div>
                        <div><strong>📞 Hotline:</strong> <span style="color:#4CAF50;font-weight:700;">${hotline.hotline || 'N/A'}</span></div>
                        <div><strong>🏷️ Category:</strong> ${hotline.category || 'library'}</div>
                        ${hotline.city ? `<div><strong>🏙️ City:</strong> ${hotline.city}</div>` : ''}
                        ${hotline.coverage_radius ? `<div><strong>📡 Coverage:</strong> ${(hotline.coverage_radius / 1000).toFixed(1)}km radius</div>` : ''}
                    </div>
                </div>
            `);
            
            markers[hotline._id || hotline.id] = marker;
        }
    });
    
    const visibleCount = Object.keys(markers).length;
    const hiddenCount = filteredHotlines.filter(h => hiddenCategories.has(h.category || 'library')).length;
    
    console.log(`[HOTLINES] ✓ Displayed ${visibleCount} markers (${hiddenCount} hidden by category filter)`);
    
    // Fit bounds to show all visible markers
    if (visibleCount > 0) {
        const bounds = L.latLngBounds(Object.values(markers).map(m => m.getLatLng()));
        map.fitBounds(bounds, { padding: [50, 50], maxZoom: 12 });
    }
}

// ============================================
// CATEGORY COLORS
// ============================================
function getCategoryColor(category) {
    const colors = {
        'coastguard': '#2196F3',
        'red_cross': '#F44336',
        'disaster': '#FF9800',
        'police': '#3F51B5',
        'navy': '#00BCD4',
        'fire': '#E91E63',
        'mdrrmo': '#9C27B0',
        'library': '#66bb6a',
        'custom': '#FFC107'
    };
    return colors[category] || '#66bb6a';
}

// ============================================
// ATTACH EVENT LISTENERS
// ============================================
function attachListeners() {
    // View on map
    document.querySelectorAll('.view-hotline').forEach(btn => {
        btn.addEventListener('click', (e) => {
            e.stopPropagation();
            const id = e.target.getAttribute('data-id');
            const hotline = allHotlines.find(h => (h._id || h.id) === id);
            
            if (hotline && hotline.lat && hotline.lng) {
                // Temporarily show marker if hidden
                const category = hotline.category || 'library';
                const wasHidden = hiddenCategories.has(category);
                
                if (wasHidden) {
                    hiddenCategories.delete(category);
                    updateLegendCounts();
                    displayMarkers();
                }
                
                map.setView([parseFloat(hotline.lat), parseFloat(hotline.lng)], 14);
                if (markers[id]) {
                    markers[id].openPopup();
                }
            }
        });
    });
    
    // Edit custom hotline
    document.querySelectorAll('.edit-hotline').forEach(btn => {
        btn.addEventListener('click', (e) => {
            e.stopPropagation();
            const id = e.target.getAttribute('data-id');
            const hotline = allHotlines.find(h => h._id === id);
            if (hotline) {
                openEditForm(hotline);
            }
        });
    });
    
    // Delete custom hotline
    document.querySelectorAll('.delete-hotline').forEach(btn => {
        btn.addEventListener('click', async (e) => {
            e.stopPropagation();
            const id = e.target.getAttribute('data-id');
            const hotline = allHotlines.find(h => h._id === id);
            
            if (confirm(`Delete ${hotline?.name || 'this hotline'}?`)) {
                await deleteHotline(id);
            }
        });
    });
}

// ============================================
// LEGEND INTERACTIONS (UPDATED)
// ============================================
document.querySelector('.legend').addEventListener('click', (e) => {
    const badge = e.target.closest('span[data-cat]');
    if (!badge) return;
    
    const category = badge.getAttribute('data-cat');
    const count = allHotlines.filter(h => (h.category || 'library') === category).length;
    
    // Don't allow clicking if no items
    if (count === 0) return;
    
    // Check if clicked on visibility icon area (left 25% of badge)
    const rect = badge.getBoundingClientRect();
    const clickX = e.clientX - rect.left;
    const isVisibilityClick = clickX < rect.width * 0.25;
    
    if (e.ctrlKey || e.metaKey || isVisibilityClick) {
        // CTRL+Click or clicking visibility icon = Toggle visibility
        if (hiddenCategories.has(category)) {
            hiddenCategories.delete(category);
            console.log(`[HOTLINES] Showing category: ${category}`);
        } else {
            hiddenCategories.add(category);
            console.log(`[HOTLINES] Hiding category: ${category}`);
        }
        updateLegendCounts();
        displayMarkers();
    } else {
        // Normal click = Filter
        if (activeLegendFilter === category) {
            activeLegendFilter = null;
            document.querySelectorAll('.legend span[data-cat]').forEach(b => {
                b.classList.remove('active');
            });
            console.log('[HOTLINES] Legend filter cleared');
        } else {
            activeLegendFilter = category;
            document.querySelectorAll('.legend span[data-cat]').forEach(b => {
                b.classList.remove('active');
            });
            badge.classList.add('active');
            console.log(`[HOTLINES] Legend filter: ${category}`);
        }
        filterAndDisplay();
    }
});

// ============================================
// LEGEND CONTROL BUTTONS (UPDATED ICONS)
// ============================================
function addLegendControls() {
    const legend = document.querySelector('.legend');
    
    // Create control buttons container
    const controls = document.createElement('div');
    controls.className = 'legend-controls';
    controls.innerHTML = `
        <button id="show-all-btn" title="Show all categories on map">🟢 Show All</button>
        <button id="hide-all-btn" title="Hide all categories from map">⚪ Hide All</button>
        <button id="reset-filter-btn" title="Clear category filter">🔄 Reset</button>
    `;
    
    // Insert before legend badges
    legend.insertBefore(controls, legend.firstChild);
    
    // Show all categories
    document.getElementById('show-all-btn').addEventListener('click', () => {
        hiddenCategories.clear();
        updateLegendCounts();
        displayMarkers();
        console.log('[HOTLINES] All categories shown');
    });
    
    // Hide all categories
    document.getElementById('hide-all-btn').addEventListener('click', () => {
        allHotlines.forEach(h => {
            const cat = h.category || 'library';
            hiddenCategories.add(cat);
        });
        updateLegendCounts();
        displayMarkers();
        console.log('[HOTLINES] All categories hidden');
    });
    
    // Reset filter
    document.getElementById('reset-filter-btn').addEventListener('click', () => {
        activeLegendFilter = null;
        document.querySelectorAll('.legend span[data-cat]').forEach(b => {
            b.classList.remove('active');
        });
        filterAndDisplay();
        console.log('[HOTLINES] Filter reset');
    });
}

// ============================================
// ADD/EDIT FORM
// ============================================
const addBox = document.getElementById('hl-add-box');
const addToggle = document.getElementById('hl-toggle-add');
const addForm = document.getElementById('hl-add-form');
const cancelEditBtn = document.getElementById('hl-cancel-edit');
const formTitle = document.getElementById('hl-form-title');
const submitBtn = document.getElementById('hl-submit-btn');
const addMsg = document.getElementById('hl-add-msg');

addToggle.addEventListener('click', (e) => {
    e.preventDefault();
    e.stopPropagation();
    
    const isCollapsed = addBox.classList.toggle('collapsed');
    
    if (isCollapsed) {
        addToggle.classList.remove('active');
        addToggle.textContent = '+ Add Custom';
    } else {
        addToggle.classList.add('active');
        addToggle.textContent = '− Close';
        document.getElementById('hl-add-name').focus();
    }
});

function openEditForm(hotline) {
    document.getElementById('hl-edit-id').value = hotline._id;
    document.getElementById('hl-add-name').value = hotline.name;
    document.getElementById('hl-add-location').value = hotline.location;
    document.getElementById('hl-add-phone').value = hotline.hotline;
    document.getElementById('hl-add-lat').value = hotline.lat || '';
    document.getElementById('hl-add-lng').value = hotline.lng || '';
    
    formTitle.textContent = 'Edit Hotline';
    submitBtn.textContent = 'Update';
    cancelEditBtn.classList.remove('hidden');
    addBox.classList.remove('collapsed');
    addToggle.classList.add('active');
    addToggle.textContent = '− Close';
}

function resetForm() {
    addForm.reset();
    formTitle.textContent = 'Add Hotline';
    submitBtn.textContent = 'Add';
    cancelEditBtn.classList.add('hidden');
    addMsg.textContent = '';
}

cancelEditBtn.addEventListener('click', (e) => {
    e.preventDefault();
    resetForm();
});

addForm.addEventListener('submit', async (e) => {
    e.preventDefault();
    
    const id = document.getElementById('hl-edit-id').value;
    const data = {
        name: document.getElementById('hl-add-name').value.trim(),
        location: document.getElementById('hl-add-location').value.trim(),
        hotline: document.getElementById('hl-add-phone').value.trim(),
        lat: parseFloat(document.getElementById('hl-add-lat').value) || 0,
        lng: parseFloat(document.getElementById('hl-add-lng').value) || 0,
        category: 'custom'
    };
    
    if (!data.name || !data.location || !data.hotline) {
        addMsg.textContent = 'Name, location, and phone required';
        addMsg.style.color = '#ef5350';
        return;
    }
    
    try {
        const url = id ? `/api/hotlines/${id}` : '/api/hotlines';
        const method = id ? 'PATCH' : 'POST';
        
        addMsg.textContent = 'Saving...';
        addMsg.style.color = '#81c784';
        
        const response = await fetch(url, {
            method: method,
            headers: { 'Content-Type': 'application/json' },
            body: JSON.stringify(data)
        });
        
        const result = await response.json();
        
        if (result.success) {
            addMsg.style.color = '#66bb6a';
            addMsg.textContent = id ? 'Updated!' : 'Added!';
            
            setTimeout(() => {
                resetForm();
                addBox.classList.add('collapsed');
                addToggle.classList.remove('active');
                addToggle.textContent = '+ Add Custom';
                loadHotlines();
            }, 1000);
        } else {
            addMsg.style.color = '#ef5350';
            addMsg.textContent = result.error || 'Failed';
        }
    } catch (error) {
        addMsg.style.color = '#ef5350';
        addMsg.textContent = 'Network error';
    }
});

// ============================================
// DELETE HOTLINE
// ============================================
async function deleteHotline(id) {
    try {
        const response = await fetch(`/api/hotlines/${id}`, {
            method: 'DELETE'
        });
        
        const result = await response.json();
        
        if (result.success) {
            console.log('[HOTLINES] ✓ Deleted');
            loadHotlines();
        } else {
            alert(result.error || 'Delete failed');
        }
    } catch (error) {
        alert('Network error');
    }
}

// ============================================
// MODE TOGGLE (ALL / CUSTOM)
// ============================================
document.getElementById('hl-mode-toggle').addEventListener('click', (e) => {
    const btn = e.target.closest('button[data-mode]');
    if (!btn) return;
    
    currentMode = btn.getAttribute('data-mode');
    
    // Clear legend filter when switching modes
    activeLegendFilter = null;
    document.querySelectorAll('.legend span[data-cat]').forEach(b => {
        b.classList.remove('active');
    });
    
    document.querySelectorAll('#hl-mode-toggle button[data-mode]').forEach(b => {
        b.classList.remove('active');
    });
    btn.classList.add('active');
    
    filterAndDisplay();
});

// ============================================
// SEARCH
// ============================================
document.getElementById('hl-search').addEventListener('input', filterAndDisplay);

// ============================================
// SHOW ERROR
// ============================================
function showError(message) {
    const list = document.getElementById('hl-list');
    list.innerHTML = `<div style="padding:16px;text-align:center;color:#ef5350;">${message}</div>`;
}

// ============================================
// INITIALIZE ON PAGE LOAD
// ============================================
document.addEventListener('DOMContentLoaded', () => {
    console.log('[HOTLINES] Page loaded');
    addLegendControls(); // Add control buttons
    initMap();
});