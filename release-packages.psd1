@{
  Common = @(
    'README.md'
    'LICENSE'
    'logo.jpg'
  )
  Packages = @(
    @{
      Name = 'adf2dms-{build_number}.zip'
      Files = @('{common}', 'adf2dms.exe')
    }
    @{
      Name = 'adf2dms-{build_number}-win32.zip'
      Files = @('{common}', 'adf2dms-win32.exe')
    }
    @{
      Name = 'adf2dms-{build_number}-sse42.zip'
      Files = @('{common}', 'adf2dms-sse42.exe')
    }
    @{
      Name = 'adf2dms-{build_number}-avx2.zip'
      Files = @('{common}', 'adf2dms-avx2.exe')
    }
    @{
      Name = 'adf2dms-{build_number}-upx.zip'
      Files = @('{common}', 'adf2dms-upx.exe')
      Upx = $true
    }
    @{
      Name = 'adf2dms-{build_number}-win32-upx.zip'
      Files = @('{common}', 'adf2dms-win32-upx.exe')
      Upx = $true
    }
    @{
      Name = 'adf2dms-{build_number}-sse42-upx.zip'
      Files = @('{common}', 'adf2dms-sse42-upx.exe')
      Upx = $true
    }
    @{
      Name = 'adf2dms-{build_number}-avx2-upx.zip'
      Files = @('{common}', 'adf2dms-avx2-upx.exe')
      Upx = $true
    }
  )
}
