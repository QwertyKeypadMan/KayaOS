import zipfile

path = "assets/demo.zip"
with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED) as z:
    z.writestr("merhaba.txt", "Merhaba KayaOS! Bu dosya demo.zip icinden cikarildi.\n")
    z.writestr("alt/bilgi.txt", "Alt klasor testi: deflate ile sikistirilmis icerik.\n")
print(path, "olusturuldu")
