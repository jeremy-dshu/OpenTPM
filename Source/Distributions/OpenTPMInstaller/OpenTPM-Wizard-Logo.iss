{ Shared painting only. Callers supply pixel bounds to preserve DPI rounding. }
function StretchBlt(Destination: HDC; X, Y, Width, Height: Integer;
  Source: HDC; SourceX, SourceY, SourceWidth, SourceHeight: Integer;
  Operation: Cardinal): Boolean;
  external 'StretchBlt@gdi32.dll stdcall';
function SetStretchBltMode(DC: HDC; Mode: Integer): Integer;
  external 'SetStretchBltMode@gdi32.dll stdcall';
function SetBrushOrgEx(DC: HDC; X, Y: Integer; PreviousOrigin: NativeUInt): Boolean;
  external 'SetBrushOrgEx@gdi32.dll stdcall';

procedure PaintWizardLogo(BackgroundColor: TColor; Opacity, Left, Top, Size: Integer);
var
  Source, Background: TBitmap;
begin
  Source := TBitmap.Create;
  Background := TBitmap.Create;
  try
    Source.Assign(WizardForm.WizardSmallBitmapImage.PngImage);
    Background.Width := WizardForm.OuterNotebook.ClientWidth;
    Background.Height := WizardForm.OuterNotebook.ClientHeight;
    Background.Canvas.Brush.Color := BackgroundColor;
    Background.Canvas.Pen.Color := BackgroundColor;
    Background.Canvas.Rectangle(0, 0, Background.Width, Background.Height);
    if (SetStretchBltMode(Background.Canvas.Handle, 4) = 0) or
       not SetBrushOrgEx(Background.Canvas.Handle, 0, 0, 0) or
       not StretchBlt(Background.Canvas.Handle, Left, Top, Size, Size,
         Source.Canvas.Handle, 0, 0, Source.Width, Source.Height, $00CC0020) then
      RaiseException('Could not prepare the logo background');
    WizardSetBackImage([Background], False, False, Opacity);
  finally
    Background.Free;
    Source.Free;
  end;
end;
