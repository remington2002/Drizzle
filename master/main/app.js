let timer = null;

/* Le catalogue n'est plus charge en bloc dans la page : il peut contenir des
   centaines d'especes. On interroge /api/especes?q= a la recherche, et
   /api/espece?id= pour la fiche du pot. */

/* Affecte une espece a un pot. Utilisee par le panneau de recherche. */

/* Recherche dans le catalogue : l'utilisateur tape un mot, choisit dans les
   correspondances, et ajoute. C'est la seule action qu'il ait a faire. */
let resultats = [];
let fenetreRecherche = null;   /* minuterie du re-essai pendant un telechargement */

/* Fiche complete d'une espece. Mise en cache par id : pendant un
   rafraichissement toutes les 2 s, on ne redemande pas la meme fiche. */
let cacheFiches = {};

async function ficheEspece(id) {
  if (cacheFiches[id]) return cacheFiches[id];
  try {
    const r = await fetch('/api/espece?id=' + encodeURIComponent(id), {
    });
    if (!r.ok) return null;
    const d = await r.json();
    cacheFiches[id] = d;
    return d;
  } catch (e) {
    return null;   /* Pas de fiche : la carte reste utilisable sans le detail. */
  }
}

async function chercher(texte) {
  const zone = document.getElementById('resultats');
  if (!zone) return;
  if (!texte || texte.trim().length < 2) {
    zone.innerHTML = '<p class="vide">Tapez au moins 2 lettres.</p>';
    return;
  }
  try {
    const r = await fetch('/api/especes?q=' + encodeURIComponent(texte), {
    });
    if (!r.ok) throw new Error('HTTP ' + r.status);
    const d = await r.json();
    resultats = d.especes || [];

    /* Le serveur telecharge le catalogue depuis GitHub a la premiere
       recherche, puis le garde 24 h. Il repond tout de suite avec ce qu'il a
       et signale "maj" : on redemande dans deux secondes plutot que de faire
       attendre la requete le temps de la poignee de main TLS. */
    if (d.maj) {
      zone.innerHTML = '<p class="vide">Recherche du catalogue en ligne…</p>';
      clearTimeout(fenetreRecherche);
      fenetreRecherche = setTimeout(() => chercher(texte), 2500);
      return;
    }

    if (resultats.length === 0) {
      zone.innerHTML = '<p class="vide">Aucune plante trouvée pour « ' +
        echapper(texte) + ' ».</p>' +
        '<p class="vide">' + (d.total || 0) + ' plante(s) au catalogue.</p>';
      return;
    }
    /* Les libelles viennent du catalogue JSON (fichier modifiable) : tout
       passe par echapper() avant innerHTML. Aucun contenu brut n'est injecte. */
    zone.innerHTML = resultats.map(e =>
      /* Le profil n'est connu qu'apres telechargement de la fiche : sur un
         resultat d'index, on n'affiche pas « eau » tout seul. */
      '<div class="res"><div><b>' + echapper(e.libelle) + '</b>' +
      (e.profil ? '<span class="prof">eau ' + echapper(e.profil) + '</span>' : '') + '</div>' +
      '<button class="btn aj" data-id="' + Number(e.id) +
        '" data-cle="' + echapper(e.nom) + '">Ajouter</button></div>'
    ).join('') +
    '<p class="vide">' + resultats.length + ' plante(s) sur ' + d.total + ' au catalogue.</p>';

    /* Ecouteurs poses par addEventListener plutot qu'un onclick inline :
       le nom du pot contient des tirets et vient du reseau, le passer dans
       un attribut HTML demanderait un echappement a trois niveaux. */
    zone.querySelectorAll('button.aj').forEach(b => {
      b.addEventListener('click', () =>
        ajouterEspece(Number(b.dataset.id), b.dataset.cle));
    });
  } catch (e) {
    zone.innerHTML = '<p class="vide">Catalogue injoignable : ' + e.message + '</p>';
  }
}

/* Ajoute l'espece au pot courant. Le pot garde son nom, seule la fiche
   change. `nomPot` est passe par un module-scope pour eviter un troisieme
   niveau d'echappement (attribut HTML -> JS -> URL). */
let potEnCours = '';

async function ajouterEspece(idEspece, cleEspece) {
  if (!potEnCours) return;
  try {
    /* On envoie le nom stable ET l'id : le serveur prefere le nom, parce que
       le catalogue a pu etre retelecharge entre l'affichage et ce clic. */
    const r = await poster('/api/espece?pot=' + encodeURIComponent(potEnCours) +
                           '&id=' + encodeURIComponent(idEspece) +
                           (cleEspece ? '&nom=' + encodeURIComponent(cleEspece) : ''));
    const d = await r.json();
    if (!d.ok) throw new Error(d.erreur || 'refus');
    fermerRecherche();
    await charger();
  } catch (e) {
    alert("L'espèce n'a pas pu être enregistrée : " + e.message);
  }
}

/* Ouvre le panneau de recherche pour un pot donne. */
function ouvrirRecherche(nomPot) {
  potEnCours = nomPot;
  const p = document.getElementById('rech');
  if (!p) return;
  p.hidden = false;
  const champ = document.getElementById('q');
  champ.value = '';
  champ.focus();
  document.getElementById('resultats').innerHTML =
    '<p class="vide">Tapez le nom de votre plante (ex. cactus, figuier…)</p>';
}

function fermerRecherche() {
  const p = document.getElementById('rech');
  if (p) p.hidden = true;
  potEnCours = '';
}

/* Echappement HTML : les libelles viennent du catalogue JSON, donc d'un
   fichier modifiable. Sans ca, un libelle peutvirer en script dans la page. */
function echapper(s) {
  return String(s === undefined || s === null ? '' : s)
    .replace(/&/g, '&amp;').replace(/</g, '&lt;').replace(/>/g, '&gt;')
    .replace(/"/g, '&quot;').replace(/'/g, '&#39;');
}

/* Renvoie true si l'etat a pu etre lu. */
async function charger() {
  try {
    const r = await fetch('/api/etat', {
    });
    if (r.status === 401) return false;
    if (!r.ok) throw new Error('HTTP ' + r.status);
    const d = await r.json();
    /* Fiche de l'espece du pot : le serveur ne renvoie que l'id, la fiche
       est lue a la demande. Une seule requete par pot, et seulement si le
       pot a une espece : sans ca on interrogerait le catalogue pour rien. */
    for (const p of d.pots) {
      if (p.espece_id >= 0 && !p.fiche) {
        p.fiche = await ficheEspece(p.espece_id);
      }
    }
    afficher(d.pots);
    const pill = document.getElementById('etat-reseau');
    pill.className = 'pill ok';
    pill.innerHTML = '<i></i> connecté';
    return true;
  } catch (e) {
    const pill = document.getElementById('etat-reseau');
    pill.className = 'pill err';
    pill.innerHTML = '<i></i> injoignable';
    return false;
  }
}

function afficher(pots) {
  const zone = document.getElementById('zone');
  const compte = document.getElementById('compte');
  const bandeau = document.getElementById('bandeau');
  const note = document.getElementById('note-mqtt');

  compte.textContent = pots.length + (pots.length > 1 ? ' pots' : ' pot');

  if (pots.length === 0) {
    zone.innerHTML = '<div class="empty"><b>Aucun pot pour le moment</b>' +
      'Le maître écoute sur le port 1883. Dès qu\'un pot publie sa première ' +
      'mesure, il apparaît ici.</div>';
    bandeau.style.display = 'none';
    note.style.display = 'block';
    return;
  }
  note.style.display = 'none';

  const muets = pots.filter(p => p.muet).length;
  if (muets > 0) {
    document.getElementById('bandeau-txt').innerHTML =
      '<b>' + muets + ' pot' + (muets > 1 ? 's ne répondent' : ' ne répond') +
      ' plus.</b> Dernière mesure il y a plus d\'une minute.';
    bandeau.style.display = 'flex';
  } else {
    bandeau.style.display = 'none';
  }

  zone.innerHTML = '<div class="grid">' + pots.map(carte).join('') + '</div>';

  /* Boutons "Choisir l'espece" : ecouteurs poses apres le rendu. Le nom du
     pot vient du reseau, il ne passe jamais dans un attribut JS inline. */
  zone.querySelectorAll('button.sel-b').forEach(b => {
    b.addEventListener('click', () => ouvrirRecherche(b.dataset.pot));
  });
}

/* Barre d'humidite avec ses reperes.
 *
 * Deux reperes : le seuil d'arrosage (en dessous, il faut arroser) et le seuil
 * d'arret (au dessus, l'arrosage est fini). La COULEUR dit si la plante est
 * dans une situation acceptable, et pas seulement si le chiffre monte :
 *
 *   - au-dessus du seuil d'arret, une plante qui craint l'exces d'eau est en
 *     danger REEL (c'est ainsi qu'on tue un aloes) -> rouge. Pour les autres,
 *     etre au-dessus du seuil d'arret veut simplement dire "vient d'etre
 *     arrosee" -> vert.
 *   - en dessous du seuil d'arrosage, la plante a soif -> rouge.
 *
 * Sans espece choisie, on ne sait pas ce qui est acceptable : barre neutre,
 * sans reperes, plutot qu'une couleur qui affirmerait quelque chose de faux.
 */
function barreHumidite(p, h) {
  const f = p.fiche;
  if (!f || p.humidite < 0) {
    return '<div class="bar"><div class="fill" style="width:' + h + '%"></div></div>';
  }
  const min = f.seuil_arrosage, max = f.seuil_arret;
  let etat = 'ok', mot = 'correct';
  if (p.humidite < min)      { etat = 'sec'; mot = 'trop sec'; }
  else if (p.humidite > max) {
    if (f.craint_sur_arrosage) { etat = 'trempe'; mot = 'trop humide'; }
  }
  /* La barre est peinte par ZONES, pas comme une jauge qui se remplit : la
     plage acceptable est verte (entre les deux seuils), le reste rouge. On lit
     donc d'un coup d'oeil ou l'on doit etre, et la pastille dit ou l'on est.
     Une plante qui ne craint pas l'exces d'eau reste verte au-dessus du seuil
     d'arret : etre mouillee apres un arrosage n'est pas un defaut. */
  const zones = f.craint_sur_arrosage
    ? 'linear-gradient(90deg,#c0392b 0 ' + min + '%,#2f7d4f ' + min + '%,#2f7d4f ' +
      max + '%,#c0392b ' + max + '%)'
    : 'linear-gradient(90deg,#c0392b 0 ' + min + '%,#2f7d4f ' + min + '%)';
  return '<div class="bar ' + etat + '">' +
      '<div class="fill" style="width:100%;background:' + zones + '"></div>' +
      '<span class="rep" style="left:' + min + '%" title="seuil d\'arrosage"></span>' +
      '<span class="rep" style="left:' + max + '%" title="seuil d\'arret"></span>' +
      '<span class="now" style="left:' + h + '%"></span>' +
    '</div>' +
    '<div class="leg">' +
      '<span>sec &lt; ' + min + ' %</span>' +
      '<span class="etat ' + etat + '">' + mot + '</span>' +
      '<span>arrêt ' + max + ' %</span>' +
    '</div>';
}

function carte(p) {
  /* Un pot muet ne doit pas afficher sa derniere valeur comme si elle etait
     fraiche : c'est le piege classique d'un tableau de bord mensonger. */
  let cls = 'wait', txt = 'hors ligne';
  if (!p.muet) {
    if (p.arrosage)      { cls = 'water'; txt = 'arrose'; }
    else if (p.humidite < 0) { cls = 'wait'; txt = 'en attente'; }
    /* Le seuil de soif vient de l'espece choisie. Le 30 % code en dur etait
       faux pour toutes les plantes qui n'arrosent pas a 30 -- et affichait
       "soif" sur un aloes a 20 %, qui va tres bien. */
    else if (p.fiche && p.humidite < p.fiche.seuil_arrosage) { cls = 'low'; txt = 'soif'; }
    else if (!p.fiche && p.humidite < 30) { cls = 'low'; txt = 'soif'; }
    /* Le badge doit dire la meme chose que la barre. Il affichait "ok" vert
       au-dessus d'une barre rouge "trop humide" : deux avis contraires sur
       la meme carte, et c'est le vert qu'on lit en premier. */
    else if (p.fiche && p.humidite > p.fiche.seuil_arret && p.fiche.craint_sur_arrosage)
                         { cls = 'err'; txt = 'trop humide'; }
    else                 { cls = 'ok'; txt = 'ok'; }
  } else {
    cls = 'err'; txt = 'hors ligne';
  }
  /* Sonde muette : le pot repond, c'est le capteur qui ne donne rien. Sans
     cette distinction, un fil debranche et un boitier eteint s'affichent
     pareil -- et on cherche la panne au mauvais endroit. */
  if (!p.muet && p.sonde_hs) { cls = 'err'; txt = 'sonde muette'; }

  const h = p.humidite >= 0 ? p.humidite : 0;
  /* p.nom vient d'un message MQTT, donc d'une source non fiable : un pot
     malveillant ou mal code pourrait y mettre du HTML. Echange systematique
     des quatre caracteres dangereux avant insertion dans innerHTML. */
  const nom = p.nom.replace(/[<>&"]/g, c => ({'<':'&lt;','>':'&gt;','&':'&amp;','"':'&quot;'}[c]));

  return '<div class="card">' +
    '<div class="hd"><div class="ic">🪴</div>' +
      '<div><h3>' + nom + '</h3>' +
      '<div class="sp">' + (p.muet ? 'plus de signal'
                            : (p.sonde_hs ? 'la sonde ne renvoie plus rien — vérifie ses fils'
                                          : 'mesure à jour')) + '</div></div>' +
      '<span class="st ' + cls + '">' + txt + '</span>' +
    '</div>' +
    '<div class="row"><span>Plante</span><b>' +
      (p.espece_nom && p.espece_nom.length ? echapper(p.espece_nom)
                                           : '<span class="vide">aucune</span>') +
      '</b></div>' +
    '<div class="row"><span>Humidité</span>' +
      '<b>' + (p.humidite >= 0 ? p.humidite + ' %' : '—') + '</b></div>' +
    barreHumidite(p, h) +
    '<div class="row"><span>Valeur brute</span><span>' + p.brut + '</span></div>' +
    '<div class="row"><span>Dernière synchro</span><span>' +
      (p.muet ? '—' : dateSynchro(p)) + '</span></div>' +
    '<div class="row"><span>En ligne depuis</span><span>' + duree(p.en_ligne_s) + '</span></div>' +
    selecteurEspece(p) +
  '</div>';
}

/* Le seul reglage que le client doit faire. Tant qu'aucune espece n'est
   choisie, le pot ne decide rien : mieux vaut ne pas arroser que noyer. */
function selecteurEspece(p) {
  const courant = (p.espece_id === undefined || p.espece_id < 0) ? '' : String(p.espece_id);
  /* Le nom de la plante est deja affiche dans la carte ("Plante") : le
     repeter dans le bouton alourdit la ligne pour rien. */
  const libelle = courant === '' ? "Choisir l'espèce de la plante" : "Changer d'espèce";

  /* Fiche de l'espece choisie : seuils, besoin en eau, lumiere, et le conseil
     qui explique ce qui tue reellement cette plante. */
  let fiche = '';
  if (courant !== '' && p.fiche) {
    const e = p.fiche;
    /* Grille de caracteristiques, dans l'esprit des fiches botaniques. Les
       lignes dont la valeur manque sont OMISES : un catalogue qui ne renseigne
       pas la rusticite ne doit pas afficher "rusticite : -". */
    const lignes = [
      ['💧', 'Arrosage', e.seuil_arrosage + ' % → ' + e.seuil_arret + ' %'],
      ['🚿', 'Besoin en eau', e.profil],
      ['☀️', 'Exposition', e.lumiere],
      ['🧬', 'Famille', e.famille],
      ['🌿', 'Type', e.categorie],
      ['❄️', 'Rusticité', e.rusticite],
      ['🪨', 'Sol', e.sol],
      ['🍃', 'Feuillage', e.feuillage],
      ['🌸', 'Floraison', e.floraison],
      ['🌼', 'Fleurs', e.fleurs],
      ['🌍', 'Origine', e.origine],
    ];
    fiche = '<div class="fiche">' +
      lignes.filter(l => l[2] !== undefined && l[2] !== null && l[2] !== '')
        .map(l => '<div class="fl"><span><span class="ic">' + l[0] + '</span>' +
                  echapper(l[1]) + '</span><b>' + echapper(String(l[2])) + '</b></div>')
        .join('') +
      (e.craint_sur_arrosage
        ? '<div class="fl warn"><span><span class="ic">⚠️</span>Craint</span>' +
          '<b>l\'excès d\'eau</b></div>' : '') +
      (e.description ? '<p class="desc">' + echapper(e.description) + '</p>' : '') +
      (e.conseil ? '<p class="conseil">' + echapper(e.conseil) + '</p>' : '') +
      (e.source ? '<p class="src">Données : <a href="' + echapper(e.source) +
        '" target="_blank" rel="noopener">Conservation Nature</a></p>' : '') +
    '</div>';
  }

  /* Bouton plutot que liste deroulante : le catalogue peut contenir des
     centaines d'especes, une liste deroulante ne passe plus au telephone.
     L'utilisateur cherche un mot et choisit dans les correspondances. */
  const nom = echapper(p.nom);
  return '<button class="btn sel-b" data-pot="' + nom + '">' + libelle + '</button>' + fiche;
}

/* Age relatif : reste juste meme quand l'heure absolue n'est pas encore
   synchronisee. C'est l'affichage de repli, et le plus utile au quotidien. */
function duree(s) {
  if (s === undefined || s === null || s < 0) return '—';
  if (s < 60) return 'il y a ' + s + ' s';
  if (s < 3600) {
    const m = Math.floor(s / 60), r = s % 60;
    return 'il y a ' + m + ' min' + (r ? ' ' + r + ' s' : '');
  }
  const h = Math.floor(s / 3600), m = Math.floor((s % 3600) / 60);
  return 'il y a ' + h + ' h' + (m ? ' ' + m + ' min' : '');
}

/* Heure absolue, seulement si le maitre a obtenu l'heure par NTP. Une date
   de 1970 serait pire que pas de date : on ne l'affiche jamais. */
function dateSynchro(p) {
  if (!p.epoch_ms) return duree(p.age_s);
  const d = new Date(p.epoch_ms);
  if (d.getFullYear() < 2024) return duree(p.age_s);
  const pad = n => String(n).padStart(2, '0');
  return pad(d.getHours()) + ':' + pad(d.getMinutes()) + ':' + pad(d.getSeconds()) +
         ' (' + duree(p.age_s) + ')';
}

/* Rafraichissement toutes les 3 s : la mesure arrive toutes les 2 s, inutile
   de sonder plus vite. */
function boucle() {
  if (timer) clearInterval(timer);
  timer = setInterval(charger, 3000);
}


/* ---------------------------------------------------------------- */
/* Reglages                                                          */
/* ---------------------------------------------------------------- */

let vueActive = 'pots';
let timerReglages = null;

/* Nommee afficherVue et non afficher : la page avait deja un afficher(pots)
   qui dessine les cartes des pots. Le remplacer faisait disparaitre la liste
   entiere au bout de trois secondes, quand la boucle de rafraichissement
   appelait afficher(d.pots) -- sans aucune erreur visible. */
function afficherVue(nom) {
  vueActive = nom;
  document.getElementById('vue-pots').hidden = (nom !== 'pots');
  document.getElementById('vue-journal').hidden = (nom !== 'journal');
  document.getElementById('vue-reglages').hidden = (nom !== 'reglages');
  document.getElementById('nav-pots').classList.toggle('actif', nom === 'pots');
  document.getElementById('nav-journal').classList.toggle('actif', nom === 'journal');
  document.getElementById('nav-reglages').classList.toggle('actif', nom === 'reglages');
  if (nom === 'journal') chargerJournal();
  if (nom === 'reglages') { chargerReglages(); boucleReglages(); }
}

/* Journal : lecture seule. Aucun bouton pour effacer -- une trace qu'on peut
   effacer d'un clic ne prouve plus rien quand il faut expliquer une panne. */
async function chargerJournal() {
  const zone = document.getElementById('journal-liste');
  try {
    const r = await fetch('/api/journal', { cache: 'no-store' });
    if (!r.ok) return;
    const j = await r.json();
    if (!j.entrees.length) {
      zone.innerHTML = '<div class="j-vide">Rien à signaler.</div>';
      return;
    }
    zone.innerHTML = j.entrees.map(e =>
      '<div class="j-ligne"><span class="j-quand">' + (e.quand || '—') + '</span>' +
      '<span>' + e.texte.replace(/[<>&]/g, c => ({'<':'&lt;','>':'&gt;','&':'&amp;'}[c])) + '</span></div>'
    ).join('');
  } catch (e) { /* boitier en redemarrage */ }
}

/* Duree longue, sans « il y a » : pour un uptime, qu'on lit comme une
   anciennete et non comme un delai. */
function dureeUptime(s) {
  if (s < 3600) return Math.round(s / 60) + ' min';
  if (s < 86400) return Math.round(s / 3600) + ' h';
  return Math.floor(s / 86400) + ' j ' + Math.round((s % 86400) / 3600) + ' h';
}

function peindreReglages(j) {
  document.getElementById('maj-auto').checked = !!j.maj.auto;
  /* Jours : bits indexes par tm_wday (0 = dimanche), comme le firmware. */
  document.querySelectorAll('#maj-jours .jour').forEach(b => {
    const wd = Number(b.dataset.wd);
    b.classList.toggle('coche', (j.maj.jours & (1 << wd)) !== 0);
  });
  const sel = document.getElementById('maj-heure');
  if (sel.options.length === 0) {
    for (let h = 0; h < 24; h++) {
      const o = document.createElement('option');
      o.value = h;
      o.textContent = String(h).padStart(2, '0') + ' h';
      sel.appendChild(o);
    }
  }
  if (document.activeElement !== sel) sel.value = String(j.maj.heure);
  document.getElementById('maj-quand').textContent = (j.maj.auto && j.maj.jours !== 0)
    ? 'dernière vérification : ' + (j.maj.verifie_s < 0 ? 'jamais' : duree(j.maj.verifie_s))
    : (j.maj.jours === 0 ? 'aucun jour coché : jamais' 
                         : 'vérification automatique arrêtée');
  document.getElementById('maj-locale').textContent = 'v' + j.version;
  /* « pas encore vérifié » et « aucune release » ne veulent pas dire la même
     chose : afficher « à jour » sans avoir interrogé GitHub serait un
     mensonge, et c'est exactement ce que faisait la carte avant. */
  const distante = document.getElementById('maj-distante');
  if (j.maj.dispo) {
    distante.textContent = j.maj.dispo;
  } else if (j.maj.verifie_s < 0) {
    distante.textContent = 'pas encore vérifié';
  } else if (j.maj.distante) {
    /* Meme numero des deux cotes : c'est le cas normal, et il ne doit pas
       s'afficher comme une absence. */
    distante.textContent = j.maj.distante + ' — à jour';
  } else {
    distante.textContent = 'aucune release publiée';
  }

  /* Arrosage suspendu : ca doit se voir sur la page ou l'on regarde ses pots,
     pas seulement dans le journal. */
  const bandeau = document.getElementById('bandeau-arrosage');
  if (bandeau) {
    bandeau.style.display = j.arrosage && j.arrosage.verrouille ? '' : 'none';
    if (j.arrosage && j.arrosage.verrouille) {
      document.getElementById('bandeau-texte').textContent =
        'Arrosage suspendu : ' + (j.arrosage.raison || 'mise a jour') +
        '. Aucune pompe ne tourne pendant une mise a jour.';
    }
  }

  const installe = j.maj.dispo
    ? 'v' + j.maj.dispo + ' est disponible : l\'installation suspend l\'arrosage de tous les pots.'
    : '';
  document.getElementById('maj-dispo').textContent = installe;
  document.getElementById('maj-installer-ligne').style.display =
    (j.maj.dispo && !j.maj.installation.en_cours) ? '' : 'none';
  document.getElementById('maj-erreur').textContent = j.maj.installation.erreur
    ? 'dernière tentative : ' + j.maj.installation.erreur
    : '';

  const reste = j.appairage.restant_s;
  document.getElementById('pair-etat').textContent = reste > 0
    ? 'fenêtre ouverte, ' + reste + ' s'
    : 'fenêtre fermée';

  document.getElementById('net-ssid').textContent = j.reseau.ssid || 'hors ligne';
  document.getElementById('net-ip').textContent = j.reseau.ip || '—';

  document.getElementById('cat-version').textContent = 'v' + j.catalogue.version +
    ' · ' + j.catalogue.total + ' espèces';
  /* « flash » ne veut pas dire « pas d'Internet » : le maitre demarre toujours
     sur la liste embarquee et ne telecharge que si son cache a 24 h. */
  document.getElementById('cat-origine').textContent =
    j.catalogue.origine === 'github' ? 'GitHub' : 'embarquée dans le firmware';

  document.getElementById('boitier-version').textContent = j.version;
  document.getElementById('boitier-uptime').textContent = dureeUptime(j.uptime_s);
}

async function chargerReglages() {
  try {
    const r = await fetch('/api/reglages', { cache: 'no-store' });
    if (!r.ok) return;
    peindreReglages(await r.json());
  } catch (e) { /* le boitier redemarre : on retentera */ }
}

/* Un seul aller-retour : l'action et son resultat arrivent ensemble, l'ecran
   ne peut pas afficher un interrupteur qui contredit la carte. */
/* Un clic sur un jour envoie le masque complet : le firmware ne devine rien,
   et deux onglets ouverts ne peuvent pas se contredire. */
function masqueJours() {
  let m = 0;
  document.querySelectorAll('#maj-jours .jour').forEach(b => {
    if (b.classList.contains('coche')) m |= (1 << Number(b.dataset.wd));
  });
  return m;
}

function basculerJour(wd) {
  const b = document.querySelector('#maj-jours .jour[data-wd="' + wd + '"]');
  if (!b) return;
  b.classList.toggle('coche');
  posterReglage('maj_jours=' + masqueJours());
}

function changerHeure(v) {
  posterReglage('maj_heure=' + encodeURIComponent(v));
}

async function posterReglage(params) {
  try {
    const r = await poster('/api/reglages?' + params);
    if (!r.ok) { message('le maître a refusé la demande'); return; }
    const j = await r.json();
    peindreReglages(j);
    message(j.message || '');
  } catch (e) {}
}

/* ---------------------------------------------------------------- */
/* Code d'administration                                             */
/* ---------------------------------------------------------------- */

/* Le code est garde par le NAVIGATEUR, pas par le boitier : le maitre compare
   a chaque ecriture et ne se souvient de rien. Pas de session, pas de jeton a
   expirer, pas de table a maintenir -- et un redemarrage du boitier n'oblige
   pas a ressaisir le code. */
const CLE_MEMO = 'drizzle-cle';

function cleAdmin() {
  try { return localStorage.getItem(CLE_MEMO) || ''; } catch (e) { return ''; }
}

function memoriserCle(v) {
  try {
    if (v) localStorage.setItem(CLE_MEMO, v);
    else localStorage.removeItem(CLE_MEMO);
  } catch (e) { /* navigation privee : le code ne survivra pas, tant pis */ }
}

/* Un seul chemin pour les ECRITURES.
   Il ajoute le code, et si le maitre le refuse il le demande une fois puis
   rejoue la requete. Centraliser evite le pire des cas : une route qui oublie
   l'en-tete et qui echoue sans que personne ne comprenne pourquoi. */
async function poster(url, options) {
  const opts = Object.assign({ method: 'POST', cache: 'no-store' }, options || {});
  opts.headers = Object.assign({}, opts.headers, { 'X-Drizzle-Cle': cleAdmin() });
  let r = await fetch(url, opts);
  if (r.status === 401) {
    const saisie = window.prompt(
      "Code d'administration. Pour l'afficher : appui long sur le bouton du " +
      'boîtier, puis Réglages → « Afficher le code ».');
    if (!saisie) return r;
    memoriserCle(saisie.trim());
    opts.headers['X-Drizzle-Cle'] = cleAdmin();
    r = await fetch(url, opts);
  }
  return r;
}

/* Affiche le code. Le maitre refuse (403) hors de la fenetre ouverte par un
   appui long : c'est voulu, et le message doit dire quoi faire plutot que
   « erreur 403 ». */
async function afficherCode() {
  const etat = document.getElementById('admin-etat');
  const zone = document.getElementById('admin-code');
  zone.textContent = '';
  try {
    const r = await fetch('/api/admin', { method: 'POST', cache: 'no-store' });
    if (r.status === 403) {
      etat.textContent = 'appuie 3 s sur le bouton du boîtier, puis réessaie';
      return;
    }
    if (!r.ok) {
      etat.textContent = 'le maître a refusé (' + r.status + ')';
      return;
    }
    const j = await r.json();
    zone.textContent = j.cle;
    memoriserCle(j.cle);
    etat.textContent = 'enregistré dans ce navigateur';
  } catch (e) {
    etat.textContent = 'maître injoignable';
  }
}

/* Le message d'une action doit rester lisible : la boucle de rafraichissement
   repasse toutes les 2 s, elle effacerait un bandeau affiche une seconde. */
let timerMessage = null;
function message(txt) {
  const b = document.getElementById('regl-message');
  document.getElementById('regl-message-txt').textContent = txt;
  b.style.display = txt ? 'flex' : 'none';
  if (timerMessage) clearTimeout(timerMessage);
  if (txt) timerMessage = setTimeout(() => { b.style.display = 'none'; }, 6000);
}

function basculerMaj(actif) { posterReglage('maj_auto=' + (actif ? 1 : 0)); }
function verifierMaj() { posterReglage('action=maj'); }

/* Installer : geste deliberé, avec une confirmation qui dit ce qui va se passer.
   L'arrosage s'arrete, le boitier redemarre et la page va se couper : le dire
   avant evite de croire a une panne. */
function installerMaj() {
  if (!confirm('Installer la mise à jour ?\n\n' +
               'L\'arrosage de tous les pots est suspendu jusqu\'au redémarrage,\n' +
               'et cette page deviendra injoignable pendant environ une minute.')) {
    return;
  }
  posterReglage('action=maj_installer');
}
function ouvrirAppairage() { posterReglage('action=appairage'); }
function majCatalogue() { posterReglage('action=catalogue'); }

function changerWifi() {
  if (!confirm('Le Wi-Fi du maître va être redémarré en mode configuration.\n' +
               'Tu devras rejoindre son réseau et saisir le nouveau mot de passe.\n\nContinuer ?'))
    return;
  posterReglage('action=portail');
  alert('Au prochain redémarrage, appuie deux fois sur le bouton BOOT du maître.');
}

function boucleReglages() {
  if (timerReglages) clearTimeout(timerReglages);
  timerReglages = setTimeout(async () => {
    if (vueActive === 'reglages') { await chargerReglages(); boucleReglages(); }
  }, 2000);
}

(async function demarrer() {
  /* Plus de code d'acces : rien a dechiffrer pour afficher l'etat du pot.
     Le boitier decide seul quand arroser, et aucune route ne commande la pompe
     a distance -- un code ne protegerait donc que le choix de l'espece. */
  await charger();
  boucle();
})();
