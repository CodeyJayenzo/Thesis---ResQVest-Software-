document.getElementById('goToLogin').addEventListener('click', function() {
    window.location.href = "/auth?form=login";
});

document.getElementById('goToSignup').addEventListener('click', function() {
    window.location.href = "/auth?form=signup";
});