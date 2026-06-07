function showLoginForm() {
    document.getElementById('loginForm').classList.add('fade-in');
    document.getElementById('signupForm').classList.remove('fade-in');
    document.getElementById('loginForm').style.display = 'block';
    document.getElementById('signupForm').style.display = 'none';
    document.getElementById('form-title').textContent = 'Welcome Back';
    document.getElementById('form-subtitle').textContent = 'Kindly, enter your details';
    document.getElementById('toggleToSignup').classList.remove('active');
    document.getElementById('toggleToLogin').classList.add('active');
}

function showSignupForm() {
    document.getElementById('signupForm').classList.add('fade-in');
    document.getElementById('loginForm').classList.remove('fade-in');
    document.getElementById('signupForm').style.display = 'block';
    document.getElementById('loginForm').style.display = 'none';
    document.getElementById('form-title').textContent = 'Create Account';
    document.getElementById('form-subtitle').textContent = 'Join us for a safer water experience';
    document.getElementById('toggleToLogin').classList.remove('active');
    document.getElementById('toggleToSignup').classList.add('active');
}

document.getElementById('toggleToSignup').addEventListener('click', showSignupForm);
document.getElementById('toggleToLogin').addEventListener('click', showLoginForm);

const urlParams = new URLSearchParams(window.location.search);
const formType = urlParams.get('form');
if (formType === 'signup') {
    showSignupForm();
} else {
    showLoginForm();
}

function showNotification(message, isSuccess = true) {
    const notification = document.createElement('div');
    notification.className = `notification ${isSuccess ? 'success' : 'error'}`;
    notification.textContent = message;
    document.body.appendChild(notification);

    setTimeout(() => notification.classList.add('show'), 100);
    setTimeout(() => {
        notification.classList.remove('show');
        setTimeout(() => notification.remove(), 300);
    }, 3000);
}

document.getElementById('signupForm').addEventListener('submit', async function(e) {
    e.preventDefault();

    // Frontend validation
    const orgName = document.getElementById('signup-org-name').value.trim();
    const name = document.getElementById('signup-name').value.trim();
    const phone = document.getElementById('signup-phone').value.trim();
    const email = document.getElementById('signup-email').value.trim();
    const password = document.getElementById('signup-password').value;
    const birthday = document.getElementById('signup-birthday').value;

    if (!orgName || !name || !phone || !email || !password || !birthday) {
        showNotification('Please fill out all fields.', false);
        return;
    }
    // Simple email and password validation
    const emailPattern = /^[^\s@]+@[^\s@]+\.[^\s@]+$/;
    if (!emailPattern.test(email)) {
        showNotification('Please enter a valid email address.', false);
        return;
    }
    if (password.length < 6) {
        showNotification('Password must be at least 6 characters.', false);
        return;
    }

    const formData = { org_name: orgName, name, phone, email, password, birthday };

    try {
        const response = await fetch('/api/signup', {
            method: 'POST',
            headers: { 'Content-Type': 'application/json' },
            body: JSON.stringify(formData)
        });
        const data = await response.json();
        if (data.success) {
            showNotification('Account created successfully! Redirecting to login...', true);
            setTimeout(() => {
                showLoginForm();
            }, 1500);
        } else {
            showNotification(data.error || 'Failed to create account', false);
        }
    } catch {
        showNotification('Failed to create account', false);
    }
});

document.getElementById('loginForm').addEventListener('submit', async (e) => {
    e.preventDefault();
    const email = document.getElementById('login-email').value.trim();
    const password = document.getElementById('login-password').value;
    try {
        const res = await fetch('/api/login', {
            method: 'POST',
            headers: {'Content-Type':'application/json'},
            body: JSON.stringify({ email, password })
        });
        const data = await res.json();
        if (data.success) {
            showNotification('Login successful! Redirecting...', true);
            setTimeout(() => window.location.href = data.redirect, 800);
        } else {
            showNotification(data.error || 'Login failed', false);
        }
    } catch {
        showNotification('Login failed (network).', false);
    }
});