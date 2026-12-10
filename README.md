# TP de Programation Système

2ᵉ année, Majeure Informatique (ENSEA)
 
L'objectif de ce TP est de réaliser un micro shell, capable de lancer des programmes et d'afficher leur code de sortie (ou le signal qui les a arrêtés) ainsi que leur temps d'exécution. Le shell est construit progressivement, question par question : chaque étape reprend le code de la précédente et y ajoute une fonctionnalité.

## Q.1

### Objectif

Au lancement, le shell affiche un message de bienvenue puis le prompt `enseash % `.

<img width="494" height="79" alt="image" src="https://github.com/user-attachments/assets/ce6d42b8-adc3-4a35-a329-eb6d37e70d0b" />

On écrit directement sur `STDOUT_FILENO` (le descripteur 1). Les messages sont définis comme constantes en haut du fichier, ce qui permet de les modifier sans toucher au reste du code.

## Q.2

### Objectif
 
Mettre en place la boucle *read–eval–print* : lire la commande, l'exécuter, puis revenir au prompt. À ce stade, les commandes n'ont pas d'argument (`date`, `fortune`, `ls`…).

<img width="614" height="179" alt="image" src="https://github.com/user-attachments/assets/7ec23238-89dc-43c4-a707-ad92b06b911f" />

`read` lit ce que l'utilisateur tape jusqu'à la touche Entrée. Le `\n` final est remplacé par `\0` pour obtenir une chaîne C exploitable.
 Pour exécuter la commande, le shell se duplique avec `fork` :
- le **fils** remplace son code par celui du programme demandé grâce à `execlp` (le `p` signifie que le programme est cherché dans le `PATH`, on peut donc taper `date` plutôt que `/bin/date`) ;
- le **père** (le shell) attend la fin du fils avec `wait`, puis affiche à nouveau le prompt.

## Q.3

<img width="601" height="140" alt="image" src="https://github.com/user-attachments/assets/430b3fe0-eaae-4f4f-adac-4736e650f95f" />

## Q.4

<img width="606" height="148" alt="image" src="https://github.com/user-attachments/assets/d71cced6-ce76-44bd-9ae7-7c7f1fce4713" />

## Q.5

<img width="488" height="225" alt="image" src="https://github.com/user-attachments/assets/9289b799-edbe-453f-a1dc-70db760c9c6e" />

## Q.6 

<img width="619" height="341" alt="image" src="https://github.com/user-attachments/assets/8790c7f1-04f9-40bf-b5fe-249b74d418ad" />


q7 

<img width="604" height="228" alt="image" src="https://github.com/user-attachments/assets/5730a9ec-d0bc-4ce3-b09d-bb9a995dfeb3" />



q8


<img width="612" height="382" alt="image" src="https://github.com/user-attachments/assets/0ea3963c-f848-4480-9d51-c42eb1a16936" />
