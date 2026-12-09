param([Parameter(Mandatory=$true)][string]$Image)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Runtime.WindowsRuntime
Add-Type -AssemblyName System.Windows.Forms
try {
    $method = [System.WindowsRuntimeSystemExtensions].GetMethods() | Where-Object { $_.Name -eq 'AsTask' -and $_.IsGenericMethod -and $_.GetParameters().Count -eq 1 -and $_.GetGenericArguments().Count -eq 1 -and $_.GetParameters()[0].ParameterType.Name -eq 'IAsyncOperation`1' } | Select-Object -First 1
    function Await($op, $type) {
        $task = $method.MakeGenericMethod($type).Invoke($null, @($op))
        $task.GetAwaiter().GetResult()
    }
    $fileType = [Windows.Storage.StorageFile,Windows.Storage,ContentType=WindowsRuntime]
    $file = Await ($fileType::GetFileFromPathAsync($Image)) $fileType
    $stream = Await ($file.OpenReadAsync()) ([Windows.Storage.Streams.IRandomAccessStreamWithContentType,Windows.Storage.Streams,ContentType=WindowsRuntime])
    $decoderType = [Windows.Graphics.Imaging.BitmapDecoder,Windows.Graphics.Imaging,ContentType=WindowsRuntime]
    $decoder = Await ($decoderType::CreateAsync($stream)) $decoderType
    $bitmap = Await ($decoder.GetSoftwareBitmapAsync()) ([Windows.Graphics.Imaging.SoftwareBitmap,Windows.Graphics.Imaging,ContentType=WindowsRuntime])
    $engine = [Windows.Media.Ocr.OcrEngine,Windows.Foundation,ContentType=WindowsRuntime]::TryCreateFromUserProfileLanguages()
    if (!$engine) { throw 'Установите компонент распознавания текста для языка в настройках Windows.' }
    $result = Await ($engine.RecognizeAsync($bitmap)) ([Windows.Media.Ocr.OcrResult,Windows.Foundation,ContentType=WindowsRuntime])
    if (!$result.Text.Trim()) { throw 'На выделенной области не найден текст.' }
    if ([System.Windows.Forms.MessageBox]::Show("Передать распознанный текст в Google Переводчик?`n`n"+$result.Text,'Перевод на русский','YesNo') -eq 'Yes') {
        Start-Process ('https://translate.google.com/?sl=auto&tl=ru&op=translate&text='+[Uri]::EscapeDataString($result.Text))
    }
} catch { [void][System.Windows.Forms.MessageBox]::Show($_.Exception.Message,'Перевод снимка') }
