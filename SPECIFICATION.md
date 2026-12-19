# Spécification du runtime PLC Aether

## 1. Objet et statut

Ce document décrit les exigences du premier jalon d'Aether, un runtime PLC
reposant sur Zephyr pour l'ordonnancement, le temps et l'accès aux périphériques.
Il sert de référence aux développements et aux revues. Les éléments marqués
« à décider » ne constituent pas des fonctionnalités déjà disponibles.

Le premier jalon vise une exécution testable sur `native_sim`. Une cible
matérielle et son jeu d'E/S seront choisis ultérieurement. Aether n'est pas
présenté comme un système certifié pour la sûreté fonctionnelle.

## 2. Périmètre

Le runtime doit exécuter des programmes PLC écrits en C++, compilés et liés au
firmware. Il doit gérer des tâches périodiques, un cycle d'E/S explicite, les
états du runtime, la détection des défauts et des diagnostics exploitables.
Zephyr fournit les mécanismes d'exécution et les interfaces de périphériques ;
Aether définit les règles PLC au-dessus de ces mécanismes.

Hors périmètre du premier jalon : compilation ou interprétation des langages
IEC 61131-3, chargement dynamique, édition en ligne, persistance des variables,
protocoles industriels, interface de programmation distante, redondance et
certification. L'emploi du terme PLC n'implique pas une conformité à la norme
IEC 61131-3.

## 3. Modèle d'exécution

- Une configuration statique déclare les tâches, leur période, leur priorité,
  leur programme C++ et les E/S nécessaires. Une configuration invalide doit
  être refusée avant le passage en exécution, avec un diagnostic.
- Chaque tâche possède une activation périodique gérée par Zephyr. Son échéance
  est égale à sa période. Les priorités applicatives sont traduites en priorités
  Zephyr ; la configuration ne doit pas empêcher la surveillance des échéances.
- Les activations suivent une grille temporelle monotone établie au démarrage :
  la durée d'un cycle ne doit pas être ajoutée à la période. Les tâches de même
  priorité ne bénéficient d'aucune garantie d'ordre relatif.
- Pour chaque activation, le runtime acquiert les entrées, exécute une fois le
  programme sur une image cohérente de ces entrées, puis publie les sorties si
  le cycle a réussi et que le runtime est toujours autorisé à le faire.
- Une activation non terminée à son échéance est un défaut. Il ne faut ni
  lancer une seconde instance de la même tâche, ni accumuler des activations
  en attente pour les rejouer. Une activation manquée est également un défaut.
- Les programmes s'exécutent dans le même firmware et ne sont pas isolés
  matériellement les uns des autres. Ils doivent terminer avant leur échéance,
  ne pas bloquer indéfiniment et ne pas accéder directement aux sorties
  matérielles gérées par le runtime.

L'ordonnancement Zephyr est préemptif selon sa configuration et ses priorités ;
la période demandée ne constitue pas à elle seule une garantie de temps réel.
Les interruptions, les sections non préemptibles et les appels bloquants
doivent être pris en compte lors du dimensionnement. Les durées minimales de
période et la précision effectivement supportées restent à mesurer par cible.

## 4. Entrées, sorties et partage des données

- L'acquisition produit, pour chaque activation, une image d'entrées stable
  pendant l'exécution du programme. Elle ne promet pas que toutes les entrées
  physiques ont été échantillonnées simultanément.
- Les sorties calculées sont préparées séparément des sorties appliquées. Le
  runtime ne publie pas les résultats partiels d'un programme en cours. Les
  sorties physiques peuvent néanmoins être mises à jour successivement : leur
  simultanéité n'est pas garantie par cette spécification.
- Une sortie physique ne peut être possédée que par une seule tâche. Un conflit
  de propriété est une erreur de configuration. Les entrées peuvent être lues
  par plusieurs tâches ; leurs images respectives ne sont pas nécessairement
  acquises au même instant.
- Les données partagées entre tâches exigent une synchronisation explicite.
  Aucune cohérence globale entre images de tâches distinctes n'est implicite.
- Une erreur d'acquisition ou de publication est un défaut : elle est signalée
  et ne doit pas être masquée par une valeur présentée comme valide.
- L'adaptation aux E/S utilise les interfaces Zephyr et reste séparée de la
  logique PLC. Pour `native_sim`, des E/S simulées et contrôlables doivent
  permettre de vérifier le cycle sans matériel.

## 5. États et gestion des défauts

Le runtime expose au minimum les états suivants :

| État | Signification |
| --- | --- |
| Initialisation | Validation de la configuration et préparation des ressources et E/S. |
| Prêt | Initialisation réussie, sorties maintenues dans leur état sûr ; aucune tâche PLC active. |
| Exécution | Activations périodiques autorisées. |
| Défaut | Défaut mémorisé, nouvelles activations et publications normales interdites ; mise en état sûr demandée. |
| Arrêté | Exécution arrêtée et sorties maintenues dans leur état sûr. |

Une initialisation réussie mène à l'état prêt ; une commande explicite autorise
le passage en exécution. Une demande d'arrêt interdit les nouvelles activations
et publications normales, demande l'état sûr et mène à l'état arrêté une fois
les activités arrêtées. Un défaut détecté lors de l'initialisation, de
l'exécution ou de l'arrêt mène à l'état défaut. Le retour depuis cet état
requiert une action explicite après suppression de la cause et vérification que
les activités précédentes ne peuvent plus publier de sorties. Le démarrage et
la reprise ne doivent pas avoir lieu automatiquement.

Les dépassements d'échéance, activations manquées et erreurs d'E/S déclenchent
au minimum un défaut. Le diagnostic conserve la cause et, si disponibles,
l'identité de la tâche ou de l'E/S et l'instant de détection. La première cause
doit rester identifiable même si d'autres défauts suivent.

L'état sûr est défini explicitement pour chaque sortie dans la configuration ;
il ne signifie pas nécessairement la valeur zéro. Lors d'un défaut ou d'un
arrêt, le runtime interdit toute publication normale ultérieure et demande
l'application des valeurs sûres. Cette interdiction doit également couvrir la
course entre une publication en cours et la détection du défaut. Une erreur
d'application de l'état sûr doit être signalée ; le runtime ne doit pas
prétendre que les sorties physiques sont sûres si cela ne peut être confirmé.

Une tâche C++ bloquée ne peut pas être supposée annulable sans risque. Le
runtime doit empêcher la publication tardive de ses résultats, sans supposer
qu'elle s'est arrêtée. La surveillance doit pouvoir détecter une échéance
dépassée indépendamment du retour de la tâche, sous réserve que Zephyr et le
mécanisme de surveillance puissent encore s'exécuter.

**Limite de sûreté :** un défaut logiciel, une interruption bloquée, une panne
d'alimentation, un pilote défaillant ou une sortie physique défectueuse peuvent
empêcher la détection ou l'application de l'état sûr. Une application réelle
doit analyser ses risques et prévoir, si nécessaire, des protections
indépendantes, telles qu'un watchdog matériel et une chaîne de sécurité.
Aucune garantie de sûreté fonctionnelle ou de délai maximal de mise en sécurité
n'est revendiquée ici.

## 6. Diagnostics et observabilité

Le runtime doit rendre accessibles son état courant, la première cause de
défaut et les informations nécessaires pour identifier la tâche ou l'E/S
concernée. Pour chaque tâche, il doit permettre d'observer au minimum le
nombre d'activations, les dépassements ou activations manquées, ainsi que la
durée d'exécution et le retard de démarrage. Ces durées sont mesurées avec une
horloge monotone ; leur résolution et leur coût dépendent de la cible.

Les diagnostics ne doivent pas bloquer indéfiniment l'exécution ni masquer un
défaut. Leur transport et leur format ne sont pas imposés pour ce jalon.

## 7. Critères d'acceptation du premier jalon

Sur `native_sim`, avec des E/S simulées contrôlables :

1. Une configuration valide initialise le runtime en état prêt ; une
   configuration invalide, notamment une période invalide ou deux propriétaires
   d'une sortie, ne peut pas passer en exécution et produit un diagnostic.
2. Après une commande de démarrage, plusieurs tâches périodiques exécutent
   chacune leur programme C++ selon leur configuration. Les mesures de
   démarrage permettent de vérifier l'absence de dérive systématique due à
   l'ajout de la durée du cycle à la période, avec une tolérance documentée
   pour l'environnement de simulation.
3. Une modification des entrées simulées est visible dans une acquisition
   ultérieure ; le programme voit une image stable durant son activation et
   les sorties calculées ne sont publiées qu'après la fin réussie du cycle.
4. Un programme volontairement trop long déclenche un défaut observable, sans
   réentrance ni accumulation d'activations. Les sorties sûres configurées sont
   demandées et un retour tardif du programme ne peut pas les remplacer par
   des sorties normales.
5. Une erreur d'acquisition, de publication ou d'application de l'état sûr
   est observable. Une erreur d'application de l'état sûr n'est pas rapportée
   comme une mise en sécurité physique réussie.
6. Un arrêt interdit les nouvelles publications normales et demande les sorties
   sûres. Après un défaut, aucune reprise automatique n'est effectuée ; une
   reprise explicite n'est permise qu'une fois ses préconditions satisfaites.
7. Les diagnostics exposent les informations décrites à la section 6. Les
   limites de mesure et les commandes nécessaires pour reproduire les tests
   sont documentées avec l'implémentation.

Ces tests fonctionnels ne prouvent ni le respect de contraintes temporelles sur
une carte physique, ni la sûreté d'une installation.

## 8. Décisions restant à prendre

- Version de Zephyr, chaîne d'outils, version de C++ et stratégie de
  construction et de test reproductibles.
- API C++ des programmes, représentation des types et des images d'E/S,
  mécanisme de configuration et modalités exactes de commande des états.
- Mécanisme de surveillance, granularité des périodes, limites de ressources,
  politique de priorités et budget temporel sur chaque cible.
- Synchronisation des échanges inter-tâches et comportement précis des
  opérations de démarrage, d'arrêt et de reprise en présence d'une tâche bloquée.
- Première carte physique, pilotes, correspondance des E/S et moyens de
  confirmer les valeurs effectivement appliquées.
- Politique de journalisation, format des diagnostics et stratégie de watchdog
  adaptée à l'analyse de risques de la cible.
