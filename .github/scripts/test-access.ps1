param([ValidateSet('x86','x64')][string]$Platform)
$ErrorActionPreference = 'Stop'
$arch = if ($Platform -eq 'x86') { '32-bit' } else { '64-bit' }
$driver = Get-OdbcDriver -Platform $arch | Where-Object { $_.Name -match 'Access.*accdb' }
if (!$driver) {
    $file = if ($Platform -eq 'x86') { 'accessdatabaseengine.exe' } else { 'accessdatabaseengine_X64.exe' }
    $target = Join-Path $env:RUNNER_TEMP $file
    $url = "https://download.microsoft.com/download/3/5/C/35C84C36-661A-44E6-9324-8786B8DBE231/$file"
    try {
        Invoke-WebRequest $url -OutFile $target
    } catch {
        $html = (Invoke-WebRequest 'https://www.microsoft.com/en-us/download/details.aspx?id=54920').Content
        $html = [Net.WebUtility]::HtmlDecode($html).Replace('\/','/')
        $url = [regex]::Match($html, ('(?i)https://download\.microsoft\.com/[a-z0-9_./%-]+/' + [regex]::Escape($file))).Value
        if (!$url) { throw "Could not locate Microsoft's installer for $Platform" }
        Invoke-WebRequest $url -OutFile $target
    }
    $signature = Get-AuthenticodeSignature $target
    if ($signature.Status -ne 'Valid' -or $signature.SignerCertificate.Subject -notmatch 'CN=Microsoft Corporation') {
        throw 'Invalid Microsoft installer signature'
    }
    $setup = Start-Process $target -ArgumentList '/quiet','/norestart' -Wait -PassThru
    if ($setup.ExitCode -notin @(0,3010)) { throw "ACE setup failed: $($setup.ExitCode)" }
}
$env:GREENSTORE_DB = 'access'
$env:GREENSTORE_DATA = Join-Path $env:RUNNER_TEMP 'Проверка магазина Access'
$exe = (Resolve-Path 'package/Greenstore.exe').Path
& $exe init
if ($LASTEXITCODE -ne 0) { throw 'Access initialization failed' }
& $exe init
if ($LASTEXITCODE -ne 0) { throw 'Access reopen failed' }
New-Item -ItemType Directory package/data -Force | Out-Null
Copy-Item "$env:GREENSTORE_DATA/Greenstore.accdb" package/data/
$process = Start-Process $exe -PassThru -NoNewWindow
try {
    $base = 'http://127.0.0.1:8000'
    $catalog = $null
    foreach ($attempt in 1..20) {
        try { $catalog = Invoke-RestMethod "$base/api/catalog"; break }
        catch { Start-Sleep -Milliseconds 400 }
    }
    if ($catalog.products.Count -ne 300) { throw 'Wrong Access catalog size' }
    $headers = @{'X-Greenstore'='1'}
    $account = @{email='local-test@example.invalid'; name='Тест'; password='test-only-1234'} | ConvertTo-Json
    $null = Invoke-RestMethod "$base/api/register" -Method Post -Headers $headers -ContentType 'application/json; charset=utf-8' -Body $account -SessionVariable session
    $p = $catalog.products[0]
    $reviewUrl = "$base/api/reviews/$($p.pid)"
    foreach ($stars in @(4,5)) {
        $review = @{text='Проверка отзыва';stars=$stars} | ConvertTo-Json
        $null = Invoke-RestMethod $reviewUrl -Method Post -Headers $headers -ContentType 'application/json; charset=utf-8' -Body $review -WebSession $session
    }
    $votes = (Invoke-RestMethod "$base/api/catalog").ratings
    if ($votes.Count -ne 1 -or $votes[0].votes -ne 1 -or $votes[0].points -ne 5) { throw 'Wrong rating after edit' }
    $reviews = @(Invoke-RestMethod $reviewUrl -WebSession $session | ForEach-Object { $_ })
    if ($reviews.Count -ne 1 -or !$reviews[0].mine) { throw 'Wrong review owner' }
    & $exe admin 'local-test@example.invalid'
    if ($LASTEXITCODE -ne 0) { throw 'Failed to promote test account' }
    $null = Invoke-RestMethod "$base/api/admin/contact" -Method Put -Headers $headers -ContentType 'application/json' -Body '{"email":"shop@example.invalid"}' -WebSession $session
    if ((Invoke-RestMethod "$base/api/catalog").contact -ne 'shop@example.invalid') { throw 'Feedback address not saved' }
    $order = @{request_key=[guid]::NewGuid().ToString(); recipient='Тест'; phone='70000000000'; address='Тестовый адрес'; items=@(@{pid=$p.pid;price=$p.price;quantity=1})} | ConvertTo-Json -Depth 4
    $result = Invoke-RestMethod "$base/api/orders" -Method Post -Headers $headers -ContentType 'application/json; charset=utf-8' -Body $order -WebSession $session
    if (!$result.oid) { throw 'No Access order ID' }
    $orders = Invoke-RestMethod "$base/api/orders" -WebSession $session
    if ($orders.Count -ne 1 -or $orders[0].total -ne $p.price) { throw 'Wrong saved order' }
    Write-Host 'Native Access: created, reopened, read 300 products, registered customer, saved and read order.'
} finally {
    if (!$process.HasExited) { Stop-Process -Id $process.Id }
}
