# TP de Programation Système

2ᵉ année, Majeure Informatique (ENSEA)
 
L'objectif de ce TP est de réaliser un micro shell, capable de lancer des programmes et d'afficher leur code de sortie (ou le signal qui les a arrêtés) ainsi que leur temps d'exécution. Le shell est construit progressivement, question par question : chaque étape reprend le code de la précédente et y ajoute une fonctionnalité.

## Q.1 Message d'accueil et prompt

### Objectif

Au lancement, le shell affiche un message de bienvenue puis le prompt `enseash % `.

<img width="494" height="79" alt="image" src="https://github.com/user-attachments/assets/ce6d42b8-adc3-4a35-a329-eb6d37e70d0b" />

### Explication

On écrit directement sur `STDOUT_FILENO` (le descripteur 1). Les messages sont définis comme constantes en haut du fichier, ce qui permet de les modifier sans toucher au reste du code.

## Q.2 Exécution d'une commande simple (REPL)

### Objectif
 
Mettre en place la boucle *read–eval–print* : lire la commande, l'exécuter, puis revenir au prompt. À ce stade, les commandes n'ont pas d'argument (`date`, `fortune`, `ls`…).

<img width="614" height="179" alt="image" src="https://github.com/user-attachments/assets/7ec23238-89dc-43c4-a707-ad92b06b911f" />

### Explication

`read` lit ce que l'utilisateur tape jusqu'à la touche Entrée. Le `\n` final est remplacé par `\0` pour obtenir une chaîne C exploitable.
 Pour exécuter la commande, le shell se duplique avec `fork` :
- le **fils** remplace son code par celui du programme demandé grâce à `execlp` (le `p` signifie que le programme est cherché dans le `PATH`, on peut donc taper `date` plutôt que `/bin/date`) ;
- le **père** (le shell) attend la fin du fils avec `wait`, puis affiche à nouveau le prompt.

## Q.3 Sortie avec `exit` ou `<Ctrl>+D`

### Objectif
 
Quitter proprement le shell en affichant `Bye bye...`, soit en tapant `exit`, soit avec `<Ctrl>+D`.

<img width="601" height="140" alt="image" src="https://github.com/user-attachments/assets/430b3fe0-eaae-4f4f-adac-4736e650f95f" />

### Explication

Deux cas mènent à la sortie : 
- `<Ctrl>+D` envoie une fin de fichier sur l'entrée standard : `read` renvoie alors **0** octet ;
- l'utilisateur tape `exit` : on compare la ligne avec `strncmp`.

## Q.4 Code de retour ou signal dans le prompt

### Objectif
 
Afficher dans le prompt comment s'est terminée la commande précédente : `[exit:0]` pour une fin normale, `[sign:9]` si elle a été tuée par un signal.

<img width="606" height="148" alt="image" src="https://github.com/user-attachments/assets/d71cced6-ce76-44bd-9ae7-7c7f1fce4713" />

### Explication

La valeur `status` remplie par `wait` contient plusieurs informations codées sur des bits. On utilise les macros de `sys/wait.h` pour les décoder :
- `WIFEXITED` indique si le programme s'est terminé normalement, et `WEXITSTATUS` donne alors son code de retour ;
- `WIFSIGNALED` indique s'il a été arrêté par un signal, et `WTERMSIG` donne le numéro de ce signal.
 
La variable `has_status` évite d'afficher un code de retour au tout premier prompt, avant qu'aucune commande n'ait été lancée.

## Q.5 Mesure du temps d'exécution

### Objectif
 
Ajouter au prompt le temps d'exécution de la commande, par exemple `[exit:0|10ms]`.

<img width="488" height="225" alt="image" src="https://github.com/user-attachments/assets/9289b799-edbe-453f-a1dc-70db760c9c6e" />

### Explication

On relève l'heure juste avant le `fork` et juste après le retour de `wait`. La différence donne le temps réellement écoulé. `struct timespec` stocke le temps en deux parties (secondes et nanosecondes), qu'il faut combiner pour obtenir des millisecondes.

## Q.6 Commandes avec arguments

### Objectif
 
Pouvoir lancer des commandes comme `hostname -i` ou `fortune -s osfortune`.

<img width="619" height="341" alt="image" src="https://github.com/user-attachments/assets/8790c7f1-04f9-40bf-b5fe-249b74d418ad" />

### Explication

La ligne est découpée en mots à chaque espace ou tabulation avec `strtok_r`. Chaque mot est rangé dans un tableau `argv`, terminé par `NULL` comme l'exige `exec`. On passe ensuite de `execlp` (liste d'arguments fixe) à `execvp` (tableau d'arguments de taille variable).

## Q.7 Redirections `<` et `>`

### Objectif
 
Rediriger l'entrée standard depuis un fichier (`wc -l < filelist.txt`) ou la sortie standard vers un fichier (`ls > filelist.txt`).

<img width="604" height="228" alt="image" src="https://github.com/user-attachments/assets/5730a9ec-d0bc-4ce3-b09d-bb9a995dfeb3" />

### Explication

Lors du découpage, les symboles `<` et `>` ne sont pas ajoutés aux arguments : le mot qui suit est mémorisé comme fichier d'entrée ou de sortie.
La redirection se fait **dans le fils**, entre le `fork` et l'`exec` :
1. on ouvre le fichier avec `open` ;
2. `dup2` copie ce descripteur à la place de `STDIN_FILENO` (0) ou `STDOUT_FILENO` (1) ;
3. on ferme le descripteur d'origine, devenu inutile.
 
Le programme lancé par `exec` lit et écrit alors sur ses descripteurs 0 et 1 habituels, sans savoir qu'ils pointent vers des fichiers.

## Q.8 Pipe `|`

### Objectif
 
Relier la sortie d'une commande à l'entrée d'une autre, par exemple `ls | wc -l`.

<img width="612" height="382" alt="image" src="https://github.com/user-attachments/assets/0ea3963c-f848-4480-9d51-c42eb1a16936" />

### Explication

`pipe` crée un tuyau avec deux extrémités : `pipe_fd[0]` pour lire et `pipe_fd[1]` pour écrire. On lance ensuite deux fils :
- le premier redirige sa sortie standard vers l'extrémité d'écriture ;
- le second redirige son entrée standard vers l'extrémité de lecture.
 
Le shell attend les deux processus, et c'est le code de retour de la **dernière** commande qui est affiché dans le prompt, comme dans bash.


q9


<img width="711" height="243" alt="image" src="https://github.com/user-attachments/assets/09dd7824-e629-423a-b60a-9482f565416d" />
