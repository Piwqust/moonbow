/* Runs in <head> before the first paint (the server allows no inline script): the hero's entrance and the
   moments may hide what they reveal only under these classes; mo-safe shows everything after 2.5 s anyway. */
document.documentElement.classList.add('m-enter', 'mo-js');
setTimeout(() => document.documentElement.classList.add('mo-safe'), 2500);
