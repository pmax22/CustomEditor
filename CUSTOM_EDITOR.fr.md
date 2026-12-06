# CustomEditor

Fork personnel de [DDNet](https://github.com/ddnet/ddnet) centré sur l'éditeur de maps.

## Dossiers de groupes (éditeur uniquement)

Dans le panneau des calques, les groupes peuvent être rangés dans des **dossiers**, eux-mêmes imbricables, et repliables d'un clic. Pratique pour les maps avec beaucoup de groupes.

- **Add folder** (en bas de la liste) : crée un dossier et y met le groupe sélectionné.
- **Clic droit sur un dossier** : renommer, choisir le dossier parent, y mettre le groupe sélectionné, y mettre une plage de groupes (`#a` à `#b`), supprimer le dossier (les groupes sont conservés).
- **Clic droit sur un groupe → Folder** : choisir le dossier du groupe.
- **Clic sur un dossier** : replier / déplier. *Collapse all* replie aussi les dossiers.

Les dossiers ne changent **jamais** l'ordre des groupes (donc le rendu). Si les groupes d'un même dossier ne sont pas consécutifs, l'en-tête du dossier est simplement répété.

### Compatibilité

Le fichier `.map` reste 100 % compatible avec DDNet normal : les dossiers ne sont pas écrits dedans. Ils sont enregistrés dans un fichier annexe à côté de la map, `nom_de_la_map.map.editor.json`, chargé à l'ouverture de la map et réécrit à chaque sauvegarde. Une map sans fichier annexe s'ouvre normalement. Les sauvegardes automatiques n'écrivent pas de fichier annexe.

Les groupes sont identifiés par leur index (et leur nom, pour détecter un décalage) : si la map est modifiée avec un autre éditeur, un avertissement s'affiche à l'ouverture.
