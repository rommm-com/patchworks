// The texts of the programs: German (the key in the code), English, Spanish, French, Portuguese.
#include "I18n.h"

namespace smas {
namespace i18n {
namespace {

const Entry kEntries[] = {
    {{"Abbrechen", "Cancel", "Cancelar", "Annuler", "Cancelar"}},
    {{"Die ASM-Beschreibung lässt sich nicht schreiben.", "The ASM notes cannot be written.", "Las notas ASM no se pueden escribir.", "Les notes ASM ne peuvent pas être écrites.", "As notas ASM não podem ser gravadas."}},
    {{"Fertig", "Done", "Listo", "Terminé", "Pronto"}},
    {{"Ausschneiden", "Cut", "Cortar", "Couper", "Recortar"}},
    {{"Kopieren", "Copy", "Copiar", "Copier", "Copiar"}},
    {{"Einfügen", "Paste", "Pegar", "Coller", "Colar"}},
    {{"Alles auswählen", "Select all", "Seleccionar todo", "Tout sélectionner", "Selecionar tudo"}},
    {{"Original", "Original", "Original", "Original", "Original"}},
    {{"der Patch ist beschädigt", "the patch is damaged", "el parche está dañado", "le patch est endommagé", "o patch está danificado"}},
    {{"der Patch ist für ein größeres Spiel", "the patch is for a larger game", "el parche es para un juego más grande", "le patch est prévu pour un jeu plus grand", "o patch é para um jogo maior"}},
    {{"der Patch ist für eine andere ROM", "the patch is for a different ROM", "el parche es para otra ROM", "le patch est prévu pour une autre ROM", "o patch é para outra ROM"}},
    {{"die Datei ist kein IPS- oder BPS-Patch", "the file is not an IPS or BPS patch", "el archivo no es un parche IPS o BPS", "le fichier n'est pas un patch IPS ou BPS", "o arquivo não é um patch IPS ou BPS"}},
    {{"Nicht erreichbar", "Not reachable", "No alcanzable", "Inaccessible", "Inalcançável"}},
    {{"Datei nicht lesbar", "File cannot be read", "No se puede leer el archivo", "Fichier illisible", "Arquivo ilegível"}},
    {{"Bitte eine andere Datei wählen.", "Please choose another file.", "Elige otro archivo.", "Veuillez choisir un autre fichier.", "Escolha outro arquivo."}},
    {{"Datei zu groß", "File too large", "Archivo demasiado grande", "Fichier trop volumineux", "Arquivo grande demais"}},
    {{"Ziel ist eine der gelesenen Dateien", "The target is one of the files read", "El destino es uno de los archivos leídos", "La cible est l'un des fichiers lus", "O destino é um dos arquivos lidos"}},
    {{"Bitte einen neuen Namen wählen.", "Please choose a new name.", "Elige un nombre nuevo.", "Veuillez choisir un nouveau nom.", "Escolha um novo nome."}},
    {{"Zieldatei gibt es schon", "The target file exists already", "El archivo de destino ya existe", "Le fichier cible existe déjà", "O arquivo de destino já existe"}},
    {{"Speichern fehlgeschlagen", "Saving failed", "No se pudo guardar", "Échec de l'enregistrement", "Falha ao salvar"}},
    {{"Bitte einen anderen Ort wählen.", "Please choose another place.", "Elige otra ubicación.", "Veuillez choisir un autre emplacement.", "Escolha outro local."}},
    {{"kein Patch", "Not a patch", "No es un parche", "Pas un patch", "Não é um patch"}},
    {{"Bitte eine IPS- oder BPS-Datei wählen.", "Please choose an IPS or BPS file.", "Elige un archivo IPS o BPS.", "Veuillez choisir un fichier IPS ou BPS.", "Escolha um arquivo IPS ou BPS."}},
    {{"UPS-Patch", "UPS patch", "Parche UPS", "Patch UPS", "Patch UPS"}},
    {{"UPS wird nicht unterstützt. Bitte den Patch als IPS oder BPS besorgen.", "UPS is not supported. Please get the patch as IPS or BPS.", "UPS no es compatible. Consigue el parche como IPS o BPS.", "UPS n'est pas pris en charge. Veuillez obtenir le patch en IPS ou BPS.", "UPS não é compatível. Obtenha o patch como IPS ou BPS."}},
    {{"xdelta-Patch", "xdelta patch", "Parche xdelta", "Patch xdelta", "Patch xdelta"}},
    {{"xdelta wird nicht unterstützt. Bitte den Patch als IPS oder BPS besorgen.", "xdelta is not supported. Please get the patch as IPS or BPS.", "xdelta no es compatible. Consigue el parche como IPS o BPS.", "xdelta n'est pas pris en charge. Veuillez obtenir le patch en IPS ou BPS.", "xdelta não é compatível. Obtenha o patch como IPS ou BPS."}},
    {{"Patch beschädigt", "Patch damaged", "Parche dañado", "Patch endommagé", "Patch danificado"}},
    {{"Bitte den Patch neu herunterladen.", "Please download the patch again.", "Descarga el parche de nuevo.", "Veuillez télécharger à nouveau le patch.", "Baixe o patch novamente."}},
    {{"IPS-Patch", "IPS patch", "Parche IPS", "Patch IPS", "Patch IPS"}},
    {{"Patch zu groß", "Patch too large", "Parche demasiado grande", "Patch trop volumineux", "Patch grande demais"}},
    {{"Dieser Patch ist für ein größeres Spiel.", "This patch is for a larger game.", "Este parche es para un juego más grande.", "Ce patch est prévu pour un jeu plus grand.", "Este patch é para um jogo maior."}},
    {{"BPS-Patch", "BPS patch", "Parche BPS", "Patch BPS", "Patch BPS"}},
    {{"ROM leer", "ROM empty", "ROM vacía", "ROM vide", "ROM vazia"}},
    {{"Bitte die ROM-Datei des Spiels wählen.", "Please choose the ROM file of the game.", "Elige el archivo ROM del juego.", "Veuillez choisir le fichier ROM du jeu.", "Escolha o arquivo ROM do jogo."}},
    {{"keine ROM", "Not a ROM", "No es una ROM", "Pas une ROM", "Não é uma ROM"}},
    {{"Das ist keine ROM-Datei eines Spiels. Bitte die ROM-Datei wählen.", "This is not the ROM file of a game. Please choose the ROM file.", "Este no es el archivo ROM de un juego. Elige el archivo ROM.", "Ce n'est pas le fichier ROM d'un jeu. Veuillez choisir le fichier ROM.", "Este não é o arquivo ROM de um jogo. Escolha o arquivo ROM."}},
    {{"ROM passt, Kopf entfällt", "ROM fits, header is dropped", "La ROM encaja, se omite la cabecera", "La ROM convient, l'en-tête est omis", "A ROM serve, o cabeçalho é omitido"}},
    {{"ROM passt", "ROM fits", "La ROM encaja", "La ROM convient", "A ROM serve"}},
    {{"schon gepatcht", "Already patched", "Ya parcheada", "Déjà patchée", "Já corrigida com patch"}},
    {{"Bitte die unveränderte ROM wählen.", "Please choose the unchanged ROM.", "Elige la ROM sin modificar.", "Veuillez choisir la ROM non modifiée.", "Escolha a ROM sem alterações."}},
    {{"andere Fassung", "Other version", "Otra versión", "Autre version", "Outra versão"}},
    {{"Der Patch ist für eine andere Fassung der ROM. Bitte die passende Fassung wählen.", "The patch is for another version of the ROM. Please choose the matching version.", "El parche es para otra versión de la ROM. Elige la versión correcta.", "Le patch est prévu pour une autre version de la ROM. Veuillez choisir la bonne version.", "O patch é para outra versão da ROM. Escolha a versão correta."}},
    {{"ROM unbekannt", "ROM unknown", "ROM desconocida", "ROM inconnue", "ROM desconhecida"}},
    {{"Nicht prüfbar", "Cannot be checked", "No se puede comprobar", "Non vérifiable", "Não verificável"}},
    {{"Der Patch enthält keine Prüfsumme. Das Ergebnis kann fehlerhaft sein.", "The patch holds no checksum. The result may be faulty.", "El parche no contiene suma de verificación. El resultado puede ser defectuoso.", "Le patch ne contient pas de somme de contrôle. Le résultat peut être défectueux.", "O patch não contém soma de verificação. O resultado pode estar com defeito."}},
    {{"Das ist nicht die unveränderte Original-ROM. Das Ergebnis kann fehlerhaft sein.", "This is not the unchanged original ROM. The result may be faulty.", "Esta no es la ROM original sin modificar. El resultado puede ser defectuoso.", "Ce n'est pas la ROM originale non modifiée. Le résultat peut être défectueux.", "Esta não é a ROM original sem alterações. O resultado pode estar com defeito."}},
    {{"Patchen nicht möglich", "Patching not possible", "No se puede aplicar el parche", "Patch impossible à appliquer", "Não é possível aplicar o patch"}},
    {{"Bitte Patch und ROM prüfen.", "Please check patch and ROM.", "Revisa el parche y la ROM.", "Veuillez vérifier le patch et la ROM.", "Verifique o patch e a ROM."}},
    {{"Ergebnis stimmt nicht mit dem Patch überein", "The result does not match the patch", "El resultado no coincide con el parche", "Le résultat ne correspond pas au patch", "O resultado não corresponde ao patch"}},
    {{"Patch", "Patch", "Parche", "Patch", "Patch"}},
    {{"Patchen", "Patch", "Aplicar", "Patcher", "Aplicar"}},
    {{"Wählen oder hierher ziehen", "Choose or drop here", "Elegir o soltar aquí", "Choisir ou déposer ici", "Escolher ou soltar aqui"}},
    {{"Speichern unter", "Save as", "Guardar como", "Enregistrer sous", "Salvar como"}},
    {{"Über Patchworks", "About Patchworks", "Acerca de Patchworks", "À propos de Patchworks", "Sobre o Patchworks"}},
    {{"Patchworks beenden", "Quit Patchworks", "Salir de Patchworks", "Quitter Patchworks", "Sair do Patchworks"}},
    {{"Bitte diese Fassung wählen:", "Please choose this version:", "Elige esta versión:", "Veuillez choisir cette version :", "Escolha esta versão:"}},
    {{"Datei fehlt", "File missing", "Falta el archivo", "Fichier manquant", "Arquivo ausente"}},
    {{"Datei verändert", "File changed", "Archivo modificado", "Fichier modifié", "Arquivo alterado"}},
    {{"kein BPS-Patch", "Not a BPS patch", "No es un parche BPS", "Pas un patch BPS", "Não é um patch BPS"}},
    {{"Liste nicht lesbar", "List not readable", "Lista ilegible", "Liste illisible", "Lista ilegível"}},
    {{"Patches", "Patches", "Parches", "Patchs", "Patches"}},
    {{"Noch keine Patches", "No patches yet", "Aún no hay parches", "Pas encore de patchs", "Nenhum patch ainda"}},
    {{"Keine Liste gefunden", "No list found", "Ninguna lista encontrada", "Aucune liste trouvée", "Nenhuma lista encontrada"}},
    {{"Keine gültige Adresse", "Not a valid address", "Dirección no válida", "Adresse non valide", "Endereço inválido"}},
    {{"Bearbeiten", "Edit", "Editar", "Édition", "Editar"}},
    {{"Adresse…", "Address…", "Dirección…", "Adresse…", "Endereço…"}},
    {{"Adresse", "Address", "Dirección", "Adresse", "Endereço"}},
    {{"Neu laden", "Reload", "Recargar", "Recharger", "Recarregar"}},
    {{"Laden", "Load", "Cargar", "Charger", "Carregar"}},
    {{"Lädt …", "Loading …", "Cargando …", "Chargement …", "Carregando …"}},
    {{"Ordner nicht lesbar", "Folder not readable", "Carpeta ilegible", "Dossier illisible", "Pasta ilegível"}},
    {{"Keine BPS-Dateien im Ordner", "No BPS files in the folder", "No hay archivos BPS en la carpeta", "Aucun fichier BPS dans le dossier", "Nenhum arquivo BPS na pasta"}},
    {{"Gehört nicht in den Ordner:", "Does not belong in the folder:", "No pertenece a la carpeta:", "N'a pas sa place dans le dossier :", "Não pertence à pasta:"}},
    {{"enthält das ganze Spiel", "contains the whole game", "contiene el juego completo", "contient le jeu entier", "contém o jogo inteiro"}},
    {{"ROM", "ROM", "ROM", "ROM", "ROM"}},
    {{"Name fehlt", "Name missing", "Falta el nombre", "Nom manquant", "Falta o nome"}},
    {{"Version gibt es schon", "This version exists already", "Esta versión ya existe", "Cette version existe déjà", "Esta versão já existe"}},
    {{"Frei ist", "Next is", "Sigue la", "La suivante est la", "A próxima é a"}},
    {{"Bild mitspeichern", "Save the picture too", "Guardar también la imagen", "Enregistrer aussi l’image", "Salvar também a imagem"}},
    {{"Bild gibt es schon", "Picture exists already", "La imagen ya existe", "L’image existe déjà", "A imagem já existe"}},
    {{"Bild nicht gespeichert", "Picture not saved", "Imagen no guardada", "Image non enregistrée", "Imagem não guardada"}},
    {{"Bild speichern", "Save picture", "Guardar imagen", "Enregistrer l’image", "Salvar imagem"}},
};

} // namespace

const Entry* entries() {
    return kEntries;
}

size_t entryCount() {
    return sizeof(kEntries) / sizeof(kEntries[0]);
}

} // namespace i18n
} // namespace smas
