<img src="hn-kit\vscode-hn\icons\hn.svg" width="80" height="80"/>
<div align="left">
  <img src="https://img.shields.io/github/contributors/nordjkpl2/Handai?style=flat-square&color=D93636"/>
  <img src="https://img.shields.io/github/commit-activity/m/nordjkpl2/Handai?style=flat-square&color=F5C542"/>
  <img src=https://img.shields.io/github/stars/nordjkpl2/Handai?style=flat-square&color=D93636/>
  <img src=https://img.shields.io/github/forks/nordjkpl2/Handai?style=flat-square&color=F5C542/>
  <img src=https://img.shields.io/github/issues/nordjkpl2/Handai?style=flat-square/>
  <img src=https://img.shields.io/github/languages/code-size/nordjkpl2/Handai?style=flat-square/>
</div>

Abstração de c/c++ removendo coisas desnecessárias do padrão iso/de linguagem como ;, print só com "", falta de include, enum só com virgula mesmo sendo quebra de linha, código fora de função, %d %i aleatorios (hn usa {} (variavel surge dentro) ), conseguir declarar váriavel sem precisar declarar tipo toda hora como vida = 0, conseguir criar função sem precisar declarar o tipo toda hora, poluição visual incrementando recursos de linguagem high-level

você consegue escrever

```text
for (i = 0; i < 1000000; i++) {
    print("line {}\n", i)
}
```

```text
print(print aqui)
```

que compila

# Peso

só o Runtime que vc usa

# Maluquices

Sim eu adicionei borrow checker (analisador de problemas de memoria) e coisas que eu gosto que fazem sentido com o objetivo kkkkkkkkk

não boto fé que vai ter alguém que vai consumir / ver esse código então ta tudo em portugues mesmo

caso achar um bug/ou ter código pra juntar envia em issues, você tem autorização total pra usar ou melhorar o código usando ia

algumas coisas prontas igual o c++, como threads simd, foco na velocidade de execução
