# Compilando o UPBGE no Windows

Estas instruções usam a mesma configuração do workflow `Compilar UPBGE (Windows)`.

## Pré-requisitos

- Windows 10 ou 11 de 64 bits.
- Visual Studio 2022 com a carga de trabalho **Desenvolvimento para desktop com C++**.
- CMake e Git instalados e disponíveis no `PATH`.
- Git LFS instalado.

## Preparar as dependências

Abra o PowerShell. Baixe as bibliotecas uma vez; mantenha a pasta para reutilizá-las em compilações futuras:

```powershell
git lfs install
git clone --depth 1 --branch blender-v3.6-release https://projects.blender.org/blender/lib-windows_x64.git "$env:USERPROFILE\upbge-libs"
```

Se a pasta `upbge-libs` já existir, não repita o `git clone`.

## Configurar e compilar

Altere `$Source` para o caminho da pasta do código-fonte. O exemplo abaixo usa a pasta informada para este projeto:

```powershell
$Source = "C:\Users\edmar\Desktop\GITHUB\UPBGE-meu"
$Build = "$env:USERPROFILE\upbge-build"
$Lib = "$env:USERPROFILE\upbge-libs"
$LibForCMake = $Lib.Replace('\', '/')

cmake -S $Source -B $Build -G "Visual Studio 17 2022" -A x64 `
  "-DLIBDIR=$LibForCMake" `
  -DWITH_INTERNATIONAL=OFF

cmake --build $Build --config Release --target INSTALL --parallel 4
```

O resultado fica na pasta `bin\Release` dentro do diretório de build. Para compilar novamente após mudanças no código, execute apenas o comando `cmake --build`.

## GitHub Actions

O workflow pode ser iniciado manualmente em **Actions → Compilar UPBGE (Windows) → Run workflow**. Ele guarda em cache as bibliotecas LFS para reutilizá-las nas próximas execuções; a revisão do cache muda automaticamente quando a branch de dependências é atualizada. O artefato compilado fica disponível no resumo da execução por três dias.
